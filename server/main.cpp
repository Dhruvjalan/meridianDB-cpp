#include "meridian/meridian.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
constexpr Socket invalid_socket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket = int;
constexpr Socket invalid_socket = -1;
#endif

namespace {

constexpr std::size_t max_header_bytes = 16 * 1024;
constexpr std::size_t max_response_points = 5000;

void close_socket(Socket socket) {
#ifdef _WIN32
    closesocket(socket);
#else
    close(socket);
#endif
}

class SocketRuntime {
public:
    SocketRuntime() {
#ifdef _WIN32
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            throw std::runtime_error("could not initialize Winsock");
        }
#endif
    }

    ~SocketRuntime() {
#ifdef _WIN32
        WSACleanup();
#endif
    }
};

struct HttpRequest {
    std::string method;
    std::string target;
};

struct HttpResponse {
    int status = 200;
    std::string status_text = "OK";
    std::string body;
};

std::string json_escape(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (const unsigned char character : value) {
        switch (character) {
        case '"':
            escaped += "\\\"";
            break;
        case '\\':
            escaped += "\\\\";
            break;
        case '\b':
            escaped += "\\b";
            break;
        case '\f':
            escaped += "\\f";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (character < 0x20U) {
                constexpr char hex[] = "0123456789abcdef";
                escaped += "\\u00";
                escaped += hex[(character >> 4U) & 0x0fU];
                escaped += hex[character & 0x0fU];
            } else {
                escaped += static_cast<char>(character);
            }
        }
    }
    return escaped;
}

HttpResponse json_response(int status, std::string_view status_text, std::string body) {
    return {status, std::string(status_text), std::move(body)};
}

HttpResponse error_response(int status, std::string_view status_text, std::string_view message) {
    return json_response(status, status_text, "{\"error\":\"" + json_escape(message) + "\"}");
}

std::map<std::string, std::string> parse_query(std::string_view target) {
    std::map<std::string, std::string> values;
    const auto question = target.find('?');
    if (question == std::string_view::npos) {
        return values;
    }
    auto query = target.substr(question + 1);
    while (!query.empty()) {
        const auto ampersand = query.find('&');
        const auto pair = query.substr(0, ampersand);
        const auto equals = pair.find('=');
        if (equals == std::string_view::npos || equals == 0) {
            throw std::invalid_argument("query parameters must use name=value");
        }
        const std::string name(pair.substr(0, equals));
        const std::string value(pair.substr(equals + 1));
        if (!values.emplace(name, value).second) {
            throw std::invalid_argument("duplicate query parameter: " + name);
        }
        if (ampersand == std::string_view::npos) {
            break;
        }
        query.remove_prefix(ampersand + 1);
    }
    return values;
}

std::string_view required_parameter(const std::map<std::string, std::string>& values,
                                    const std::string& name) {
    const auto found = values.find(name);
    if (found == values.end()) {
        throw std::invalid_argument("missing query parameter: " + name);
    }
    return found->second;
}

double parse_double(std::string_view value, const std::string& name) {
    double result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        !std::isfinite(result)) {
        throw std::invalid_argument("invalid numeric query parameter: " + name);
    }
    return result;
}

std::size_t parse_size(std::string_view value, const std::string& name) {
    std::size_t result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
        throw std::invalid_argument("invalid integer query parameter: " + name);
    }
    return result;
}

std::string serialize_points(const std::vector<meridian::Point>& points) {
    std::ostringstream output;
    output << std::setprecision(17) << "{\"returned_count\":" << points.size() << ",\"points\":[";
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (i != 0) {
            output << ',';
        }
        const auto& point = points[i];
        output << "{\"id\":\"" << point.id << "\",\"latitude\":" << point.latitude
               << ",\"longitude\":" << point.longitude << '}';
    }
    output << "]}";
    return output.str();
}

HttpResponse handle_request(const HttpRequest& request, const meridian::Database& database) {
    if (request.method != "GET") {
        return error_response(405, "Method Not Allowed", "only GET requests are supported");
    }

    const auto question = request.target.find('?');
    const auto path = std::string_view(request.target).substr(0, question);
    if (path == "/api/health") {
        std::ostringstream body;
        body << "{\"status\":\"ok\",\"node_count\":" << database.point_count()
             << ",\"max_response_points\":" << max_response_points << '}';
        return json_response(200, "OK", body.str());
    }
    if (path != "/api/query/bbox" && path != "/api/query/radius" && path != "/api/query/knn") {
        return error_response(404, "Not Found", "endpoint not found");
    }

    try {
        const auto parameters = parse_query(request.target);
        std::vector<meridian::Point> points;
        if (path == "/api/query/bbox") {
            const meridian::BoundingBox box{
                parse_double(required_parameter(parameters, "min_lat"), "min_lat"),
                parse_double(required_parameter(parameters, "min_lon"), "min_lon"),
                parse_double(required_parameter(parameters, "max_lat"), "max_lat"),
                parse_double(required_parameter(parameters, "max_lon"), "max_lon")};
            points = database.query_bbox(box);
        } else if (path == "/api/query/radius") {
            const auto latitude = parse_double(required_parameter(parameters, "lat"), "lat");
            const auto longitude = parse_double(required_parameter(parameters, "lon"), "lon");
            const auto radius_m = parse_double(required_parameter(parameters, "radius_m"), "radius_m");
            points = database.query_radius(latitude, longitude, radius_m);
        } else if (path == "/api/query/knn") {
            const auto latitude = parse_double(required_parameter(parameters, "lat"), "lat");
            const auto longitude = parse_double(required_parameter(parameters, "lon"), "lon");
            const auto count = parse_size(required_parameter(parameters, "k"), "k");
            if (count > max_response_points) {
                throw std::invalid_argument("k cannot exceed 5000");
            }
            points = database.query_knn(latitude, longitude, count);
        }
        const auto matched_count = points.size();
        if (points.size() > max_response_points) {
            points.resize(max_response_points);
        }
        auto body = serialize_points(points);
        body.pop_back();
        body += ",\"matched_count\":" + std::to_string(matched_count) +
                ",\"truncated\":" + (matched_count > points.size() ? "true}" : "false}");
        return json_response(200, "OK", std::move(body));
    } catch (const std::invalid_argument& error) {
        return error_response(400, "Bad Request", error.what());
    } catch (const std::exception&) {
        return error_response(500, "Internal Server Error", "internal server error");
    }
}

bool receive_request(Socket client, HttpRequest& request) {
    std::string input;
    input.reserve(1024);
    std::array<char, 2048> buffer{};
    std::size_t header_end = std::string::npos;
    while (header_end == std::string::npos) {
#ifdef _WIN32
        const int received = recv(client, buffer.data(), static_cast<int>(buffer.size()), 0);
#else
        const auto received = recv(client, buffer.data(), buffer.size(), 0);
#endif
        if (received <= 0) {
            return false;
        }
        input.append(buffer.data(), static_cast<std::size_t>(received));
        if (input.size() > max_header_bytes) {
            return false;
        }
        header_end = input.find("\r\n\r\n");
    }
    const auto line_end = input.find("\r\n");
    if (line_end == std::string::npos) {
        return false;
    }
    std::istringstream first_line(input.substr(0, line_end));
    std::string version;
    if (!(first_line >> request.method >> request.target >> version) ||
        (version != "HTTP/1.1" && version != "HTTP/1.0")) {
        return false;
    }
    if (input.find("Transfer-Encoding:") != std::string::npos ||
        input.find("transfer-encoding:") != std::string::npos) {
        return false;
    }
    auto headers = input.substr(line_end + 2, header_end - line_end - 2);
    std::transform(headers.begin(), headers.end(), headers.begin(),
                   [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    if (headers.find("content-length:") != std::string::npos ||
        headers.find("transfer-encoding:") != std::string::npos) {
        return false;
    }
    return true;
}

void send_response(Socket client, const HttpResponse& response) {
    std::ostringstream message;
    message << "HTTP/1.1 " << response.status << ' ' << response.status_text << "\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << response.body.size() << "\r\n"
            << "Connection: close\r\n"
            << "X-Content-Type-Options: nosniff\r\n\r\n"
            << response.body;
    const auto data = message.str();
    std::size_t sent = 0;
    while (sent < data.size()) {
#ifdef _WIN32
        const int count = send(client, data.data() + sent,
                               static_cast<int>(std::min(data.size() - sent,
                                                         static_cast<std::size_t>(std::numeric_limits<int>::max()))),
                               0);
#else
        const auto count = send(client, data.data() + sent, data.size() - sent, 0);
#endif
        if (count <= 0) {
            return;
        }
        sent += static_cast<std::size_t>(count);
    }
}

std::uint16_t parse_port(const char* value) {
    unsigned int port = 0;
    const std::string_view text(value);
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), port);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
        port < 1024 || port > 65535) {
        throw std::invalid_argument("port must be an integer from 1024 through 65535");
    }
    return static_cast<std::uint16_t>(port);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3 || (argc > 1 && std::string_view(argv[1]) == "--help")) {
        std::cout << "Usage: meridian_server <database.mdb> [port]\n"
                     "Loads one Meridian database and serves read-only JSON queries on 127.0.0.1.\n"
                     "Default port: 8080\n";
        return argc == 2 ? 0 : 2;
    }

    try {
        const auto port = argc == 3 ? parse_port(argv[2]) : static_cast<std::uint16_t>(8080);
        const auto database = meridian::Database::load(argv[1]);
        SocketRuntime runtime;
        const Socket listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == invalid_socket) {
            throw std::runtime_error("could not create listening socket");
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        if (inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) != 1) {
            close_socket(listener);
            throw std::runtime_error("could not configure loopback address");
        }
        if (bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            close_socket(listener);
            throw std::runtime_error("could not bind to 127.0.0.1:" + std::to_string(port));
        }
        if (listen(listener, 16) != 0) {
            close_socket(listener);
            throw std::runtime_error("could not listen on the configured port");
        }
        std::cout << "Meridian API listening at http://127.0.0.1:" << port
                  << " (nodes: " << database.point_count() << ")\n";
        std::cout << "Press Ctrl+C to stop.\n";
        while (true) {
            const Socket client = accept(listener, nullptr, nullptr);
            if (client == invalid_socket) {
                continue;
            }
            HttpRequest request;
            if (receive_request(client, request)) {
                send_response(client, handle_request(request, database));
            } else {
                send_response(client, error_response(400, "Bad Request", "invalid HTTP request"));
            }
            close_socket(client);
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
