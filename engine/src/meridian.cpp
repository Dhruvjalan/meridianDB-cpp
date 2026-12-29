#include "meridian/meridian.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cctype>
#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

namespace meridian {
namespace {

constexpr double earth_radius_m = 6371008.8;
constexpr std::size_t rtree_fanout = 32;
constexpr std::uint64_t max_database_records = 100000000;
constexpr std::array<char, 8> file_magic{'M', 'E', 'R', 'I', 'D', 'B', '0', '1'};
constexpr std::uint32_t file_version = 1;
constexpr std::size_t header_size = 28;
constexpr std::size_t record_size = 24;

void validate_coordinate_or_throw(double latitude, double longitude) {
    if (!valid_coordinate(latitude, longitude)) {
        throw std::invalid_argument("latitude/longitude must be finite and within [-90, 90]/[-180, 180]");
    }
}

void validate_bbox_or_throw(const BoundingBox& box) {
    if (!valid_bbox(box)) {
        throw std::invalid_argument("invalid bounding box: expected ordered latitude/longitude bounds in range");
    }
}

template <typename UInt>
void write_little_endian(std::ostream& output, UInt value) {
    static_assert(std::is_unsigned_v<UInt>);
    for (std::size_t i = 0; i < sizeof(UInt); ++i) {
        output.put(static_cast<char>((value >> (i * 8U)) & static_cast<UInt>(0xffU)));
    }
}

template <typename UInt>
UInt read_little_endian(std::istream& input) {
    static_assert(std::is_unsigned_v<UInt>);
    UInt value = 0;
    for (std::size_t i = 0; i < sizeof(UInt); ++i) {
        const auto byte = input.get();
        if (byte == std::char_traits<char>::eof()) {
            throw std::runtime_error("database file is truncated");
        }
        value |= static_cast<UInt>(static_cast<unsigned char>(byte)) << (i * 8U);
    }
    return value;
}

std::uint64_t hash_record(std::uint64_t hash, std::uint64_t value) {
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        hash ^= static_cast<unsigned char>((value >> (i * 8U)) & 0xffU);
        hash *= 1099511628211ULL;
    }
    return hash;
}

std::string_view tag_name(std::string_view tag) {
    if (tag.empty() || tag.front() != '<') {
        return {};
    }
    tag.remove_prefix(1);
    if (!tag.empty() && tag.front() == '/') {
        return {};
    }
    const auto end = tag.find_first_of(" \t\r\n/>");
    return tag.substr(0, end);
}

std::string_view attribute(std::string_view tag, std::string_view wanted) {
    std::size_t position = 1;
    while (position < tag.size() && std::isspace(static_cast<unsigned char>(tag[position])) == 0 &&
           tag[position] != '>') {
        ++position;
    }
    while (position < tag.size()) {
        while (position < tag.size() &&
               (std::isspace(static_cast<unsigned char>(tag[position])) != 0 || tag[position] == '/')) {
            ++position;
        }
        if (position >= tag.size() || tag[position] == '>') {
            return {};
        }
        const auto name_start = position;
        while (position < tag.size() && tag[position] != '=' &&
               std::isspace(static_cast<unsigned char>(tag[position])) == 0 && tag[position] != '>') {
            ++position;
        }
        const auto name = tag.substr(name_start, position - name_start);
        while (position < tag.size() && std::isspace(static_cast<unsigned char>(tag[position])) != 0) {
            ++position;
        }
        if (position >= tag.size() || tag[position] != '=') {
            return {};
        }
        ++position;
        while (position < tag.size() && std::isspace(static_cast<unsigned char>(tag[position])) != 0) {
            ++position;
        }
        if (position >= tag.size() || (tag[position] != '"' && tag[position] != '\'')) {
            return {};
        }
        const char quote = tag[position++];
        const auto value_start = position;
        while (position < tag.size() && tag[position] != quote) {
            ++position;
        }
        if (position >= tag.size()) {
            return {};
        }
        const auto value = tag.substr(value_start, position - value_start);
        ++position;
        if (name == wanted) {
            return value;
        }
    }
    return {};
}

std::uint64_t parse_id(std::string_view value) {
    std::uint64_t result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
        throw std::runtime_error("OSM node has an invalid or missing id");
    }
    return result;
}

double parse_coordinate(std::string_view value, std::string_view field) {
    double result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
        !std::isfinite(result)) {
        throw std::runtime_error("OSM node has an invalid or missing " + std::string(field));
    }
    return result;
}

BoundingBox point_bounds(const Point& point) {
    return {point.latitude, point.longitude, point.latitude, point.longitude};
}

BoundingBox combine_bounds(const BoundingBox& a, const BoundingBox& b) {
    return {std::min(a.min_latitude, b.min_latitude), std::min(a.min_longitude, b.min_longitude),
            std::max(a.max_latitude, b.max_latitude), std::max(a.max_longitude, b.max_longitude)};
}

bool intersects(const BoundingBox& a, const BoundingBox& b) {
    return a.min_latitude <= b.max_latitude && a.max_latitude >= b.min_latitude &&
           a.min_longitude <= b.max_longitude && a.max_longitude >= b.min_longitude;
}

double latitude_center(const BoundingBox& box) {
    return (box.min_latitude + box.max_latitude) / 2.0;
}

double longitude_center(const BoundingBox& box) {
    return (box.min_longitude + box.max_longitude) / 2.0;
}

} // namespace

struct Database::Index {
    struct Node {
        BoundingBox bounds{};
        bool leaf = false;
        std::vector<std::size_t> children;
        std::vector<std::size_t> points;
    };

    std::vector<Node> nodes;
    std::size_t root = 0;
};

Database::Database() : index_(std::make_unique<Index>()) {}
Database::~Database() = default;
Database::Database(Database&&) noexcept = default;
Database& Database::operator=(Database&&) noexcept = default;

Database::Database(std::vector<Point> points)
    : points_(std::move(points)), index_(std::make_unique<Index>()) {
    rebuild_index();
}

bool valid_coordinate(double latitude, double longitude) noexcept {
    return std::isfinite(latitude) && std::isfinite(longitude) && latitude >= -90.0 && latitude <= 90.0 &&
           longitude >= -180.0 && longitude <= 180.0;
}

bool valid_bbox(const BoundingBox& box) noexcept {
    return valid_coordinate(box.min_latitude, box.min_longitude) &&
           valid_coordinate(box.max_latitude, box.max_longitude) && box.min_latitude <= box.max_latitude &&
           box.min_longitude <= box.max_longitude;
}

double haversine_distance_m(double lat1, double lon1, double lat2, double lon2) {
    validate_coordinate_or_throw(lat1, lon1);
    validate_coordinate_or_throw(lat2, lon2);
    constexpr double radians = 3.14159265358979323846 / 180.0;
    const double phi1 = lat1 * radians;
    const double phi2 = lat2 * radians;
    const double delta_phi = (lat2 - lat1) * radians;
    const double delta_lambda = (lon2 - lon1) * radians;
    const double sin_phi = std::sin(delta_phi / 2.0);
    const double sin_lambda = std::sin(delta_lambda / 2.0);
    const double a = sin_phi * sin_phi + std::cos(phi1) * std::cos(phi2) * sin_lambda * sin_lambda;
    return earth_radius_m * 2.0 * std::atan2(std::sqrt(a), std::sqrt(std::max(0.0, 1.0 - a)));
}

Database Database::import_osm_xml(const std::filesystem::path& path) {
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    if (extension == ".pbf") {
        throw std::invalid_argument("PBF input is not supported; provide an OSM XML (.osm or .xml) file");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open OSM XML input: " + path.string());
    }

    std::vector<Point> points;
    std::string tag;
    char character = 0;
    bool inside_quote = false;
    bool saw_osm_root = false;
    char quote = 0;
    while (input.get(character)) {
        if (character != '<') {
            continue;
        }
        tag.clear();
        tag.push_back(character);
        inside_quote = false;
        quote = 0;
        while (input.get(character)) {
            tag.push_back(character);
            if (inside_quote) {
                if (character == quote) {
                    inside_quote = false;
                }
            } else if (character == '"' || character == '\'') {
                inside_quote = true;
                quote = character;
            } else if (character == '>') {
                break;
            }
        }
        if (tag.empty() || tag.back() != '>') {
            throw std::runtime_error("OSM XML input ends inside a tag");
        }
        const auto element_name = tag_name(tag);
        if (element_name == "osm") {
            saw_osm_root = true;
            continue;
        }
        if (element_name != "node") {
            continue;
        }
        const Point point{parse_id(attribute(tag, "id")), parse_coordinate(attribute(tag, "lat"), "latitude"),
                          parse_coordinate(attribute(tag, "lon"), "longitude")};
        validate_coordinate_or_throw(point.latitude, point.longitude);
        points.push_back(point);
    }
    if (input.bad()) {
        throw std::runtime_error("I/O error while reading OSM XML input");
    }
    if (!saw_osm_root) {
        throw std::runtime_error("input is not an OSM XML document (missing <osm> root)");
    }
    std::sort(points.begin(), points.end(), [](const Point& a, const Point& b) { return a.id < b.id; });
    const auto duplicate = std::adjacent_find(points.begin(), points.end(),
                                              [](const Point& a, const Point& b) { return a.id == b.id; });
    if (duplicate != points.end()) {
        throw std::runtime_error("OSM XML input contains duplicate node id " + std::to_string(duplicate->id));
    }
    return Database(std::move(points));
}

void Database::save_new(const std::filesystem::path& path) const {
    std::error_code error;
    if (std::filesystem::exists(path, error)) {
        throw std::runtime_error("refusing to overwrite existing database: " + path.string());
    }
    if (error) {
        throw std::runtime_error("cannot inspect database output path: " + error.message());
    }
    if (points_.size() > max_database_records) {
        throw std::runtime_error("database exceeds the supported record limit");
    }
    std::ofstream output(path, std::ios::binary | std::ios::out);
    if (!output) {
        throw std::runtime_error("cannot create database file: " + path.string());
    }
    output.write(file_magic.data(), static_cast<std::streamsize>(file_magic.size()));
    write_little_endian(output, file_version);
    write_little_endian(output, static_cast<std::uint64_t>(points_.size()));
    std::uint64_t checksum = 14695981039346656037ULL;
    for (const auto& point : points_) {
        const auto latitude_bits = std::bit_cast<std::uint64_t>(point.latitude);
        const auto longitude_bits = std::bit_cast<std::uint64_t>(point.longitude);
        write_little_endian(output, point.id);
        write_little_endian(output, latitude_bits);
        write_little_endian(output, longitude_bits);
        checksum = hash_record(checksum, point.id);
        checksum = hash_record(checksum, latitude_bits);
        checksum = hash_record(checksum, longitude_bits);
    }
    write_little_endian(output, checksum);
    output.flush();
    if (!output) {
        throw std::runtime_error("failed while writing database file: " + path.string());
    }
}

Database Database::load(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open database file: " + path.string());
    }
    std::array<char, file_magic.size()> magic{};
    input.read(magic.data(), static_cast<std::streamsize>(magic.size()));
    if (!input || magic != file_magic) {
        throw std::runtime_error("not a Meridian database file");
    }
    if (read_little_endian<std::uint32_t>(input) != file_version) {
        throw std::runtime_error("unsupported Meridian database version");
    }
    const auto count = read_little_endian<std::uint64_t>(input);
    if (count > max_database_records ||
        count > (std::numeric_limits<std::uintmax_t>::max() - header_size) / record_size) {
        throw std::runtime_error("database record count is invalid or exceeds the supported limit");
    }
    const auto expected_size = static_cast<std::uintmax_t>(header_size) +
                               static_cast<std::uintmax_t>(count) * record_size;
    std::error_code error;
    const auto actual_size = std::filesystem::file_size(path, error);
    if (error || actual_size != expected_size) {
        throw std::runtime_error("database file has an invalid length or cannot be inspected");
    }

    std::vector<Point> points;
    points.reserve(static_cast<std::size_t>(count));
    std::uint64_t checksum = 14695981039346656037ULL;
    for (std::uint64_t i = 0; i < count; ++i) {
        const auto id = read_little_endian<std::uint64_t>(input);
        const auto latitude_bits = read_little_endian<std::uint64_t>(input);
        const auto longitude_bits = read_little_endian<std::uint64_t>(input);
        const Point point{id, std::bit_cast<double>(latitude_bits), std::bit_cast<double>(longitude_bits)};
        validate_coordinate_or_throw(point.latitude, point.longitude);
        if (!points.empty() && points.back().id >= point.id) {
            throw std::runtime_error("database node IDs are not unique and ordered");
        }
        points.push_back(point);
        checksum = hash_record(checksum, id);
        checksum = hash_record(checksum, latitude_bits);
        checksum = hash_record(checksum, longitude_bits);
    }
    if (read_little_endian<std::uint64_t>(input) != checksum) {
        throw std::runtime_error("database checksum mismatch");
    }
    return Database(std::move(points));
}

std::size_t Database::point_count() const noexcept {
    return points_.size();
}

void Database::rebuild_index() {
    index_ = std::make_unique<Index>();
    if (points_.empty()) {
        return;
    }
    std::vector<std::size_t> order(points_.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) {
        if (points_[a].latitude != points_[b].latitude) {
            return points_[a].latitude < points_[b].latitude;
        }
        return points_[a].longitude < points_[b].longitude;
    });

    std::vector<std::size_t> level;
    for (std::size_t offset = 0; offset < order.size(); offset += rtree_fanout) {
        Index::Node leaf;
        leaf.leaf = true;
        const auto end = std::min(order.size(), offset + rtree_fanout);
        leaf.points.assign(order.begin() + static_cast<std::ptrdiff_t>(offset),
                           order.begin() + static_cast<std::ptrdiff_t>(end));
        leaf.bounds = point_bounds(points_[leaf.points.front()]);
        for (const auto point_index : leaf.points) {
            leaf.bounds = combine_bounds(leaf.bounds, point_bounds(points_[point_index]));
        }
        index_->nodes.push_back(std::move(leaf));
        level.push_back(index_->nodes.size() - 1);
    }

    while (level.size() > 1) {
        std::sort(level.begin(), level.end(), [this](std::size_t a, std::size_t b) {
            const auto& left = index_->nodes[a].bounds;
            const auto& right = index_->nodes[b].bounds;
            if (latitude_center(left) != latitude_center(right)) {
                return latitude_center(left) < latitude_center(right);
            }
            return longitude_center(left) < longitude_center(right);
        });
        std::vector<std::size_t> next_level;
        for (std::size_t offset = 0; offset < level.size(); offset += rtree_fanout) {
            Index::Node parent;
            const auto end = std::min(level.size(), offset + rtree_fanout);
            parent.children.assign(level.begin() + static_cast<std::ptrdiff_t>(offset),
                                   level.begin() + static_cast<std::ptrdiff_t>(end));
            parent.bounds = index_->nodes[parent.children.front()].bounds;
            for (const auto child : parent.children) {
                parent.bounds = combine_bounds(parent.bounds, index_->nodes[child].bounds);
            }
            index_->nodes.push_back(std::move(parent));
            next_level.push_back(index_->nodes.size() - 1);
        }
        level = std::move(next_level);
    }
    index_->root = level.front();
}

std::vector<Point> Database::query_bbox(const BoundingBox& box) const {
    validate_bbox_or_throw(box);
    std::vector<Point> result;
    if (points_.empty()) {
        return result;
    }
    std::vector<std::size_t> pending{index_->root};
    while (!pending.empty()) {
        const auto node_id = pending.back();
        pending.pop_back();
        const auto& node = index_->nodes[node_id];
        if (!intersects(node.bounds, box)) {
            continue;
        }
        if (node.leaf) {
            for (const auto point_index : node.points) {
                const auto& point = points_[point_index];
                if (point.latitude >= box.min_latitude && point.latitude <= box.max_latitude &&
                    point.longitude >= box.min_longitude && point.longitude <= box.max_longitude) {
                    result.push_back(point);
                }
            }
        } else {
            pending.insert(pending.end(), node.children.begin(), node.children.end());
        }
    }
    std::sort(result.begin(), result.end(), [](const Point& a, const Point& b) { return a.id < b.id; });
    return result;
}

std::vector<Point> Database::query_radius(double latitude, double longitude, double radius_m) const {
    validate_coordinate_or_throw(latitude, longitude);
    if (!std::isfinite(radius_m) || radius_m < 0.0) {
        throw std::invalid_argument("radius must be finite and non-negative");
    }
    if (radius_m >= 3.14159265358979323846 * earth_radius_m) {
        return query_knn(latitude, longitude, points_.size());
    }
    const double angular_radius = radius_m / earth_radius_m;
    const double latitude_delta = angular_radius * 180.0 / 3.14159265358979323846;
    const double min_latitude = std::max(-90.0, latitude - latitude_delta);
    const double max_latitude = std::min(90.0, latitude + latitude_delta);
    double longitude_delta = 180.0;
    const double cosine = std::cos(latitude * 3.14159265358979323846 / 180.0);
    if (min_latitude > -90.0 && max_latitude < 90.0 && std::abs(cosine) > 1e-12) {
        const double ratio = std::min(1.0, std::sin(angular_radius) / std::abs(cosine));
        longitude_delta =
            std::min(180.0, std::asin(ratio) * 180.0 / 3.14159265358979323846);
    }

    std::vector<Point> candidates;
    if (longitude_delta >= 180.0) {
        candidates = query_bbox({min_latitude, -180.0, max_latitude, 180.0});
    } else if (longitude - longitude_delta < -180.0) {
        candidates = query_bbox({min_latitude, -180.0, max_latitude, longitude + longitude_delta});
        auto other = query_bbox({min_latitude, longitude - longitude_delta + 360.0, max_latitude, 180.0});
        candidates.insert(candidates.end(), other.begin(), other.end());
    } else if (longitude + longitude_delta > 180.0) {
        candidates = query_bbox({min_latitude, longitude - longitude_delta, max_latitude, 180.0});
        auto other = query_bbox({min_latitude, -180.0, max_latitude, longitude + longitude_delta - 360.0});
        candidates.insert(candidates.end(), other.begin(), other.end());
    } else {
        candidates = query_bbox({min_latitude, longitude - longitude_delta, max_latitude, longitude + longitude_delta});
    }
    candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [=](const Point& point) {
                         return haversine_distance_m(latitude, longitude, point.latitude, point.longitude) > radius_m;
                     }),
                     candidates.end());
    std::sort(candidates.begin(), candidates.end(), [=](const Point& a, const Point& b) {
        const double a_distance = haversine_distance_m(latitude, longitude, a.latitude, a.longitude);
        const double b_distance = haversine_distance_m(latitude, longitude, b.latitude, b.longitude);
        if (a_distance != b_distance) {
            return a_distance < b_distance;
        }
        return a.id < b.id;
    });
    return candidates;
}

std::vector<Point> Database::query_knn(double latitude, double longitude, std::size_t count) const {
    validate_coordinate_or_throw(latitude, longitude);
    std::vector<Point> result = points_;
    std::sort(result.begin(), result.end(), [=](const Point& a, const Point& b) {
        const double a_distance = haversine_distance_m(latitude, longitude, a.latitude, a.longitude);
        const double b_distance = haversine_distance_m(latitude, longitude, b.latitude, b.longitude);
        if (a_distance != b_distance) {
            return a_distance < b_distance;
        }
        return a.id < b.id;
    });
    if (result.size() > count) {
        result.resize(count);
    }
    return result;
}

} // namespace meridian
