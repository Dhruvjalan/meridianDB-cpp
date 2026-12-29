#include "meridian/meridian.hpp"

#include <charconv>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

double parse_double(std::string_view value, const char* name) {
    double result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
        throw std::invalid_argument(std::string("invalid ") + name + ": " + std::string(value));
    }
    return result;
}

std::size_t parse_size(std::string_view value, const char* name) {
    std::size_t result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (value.empty() || parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
        throw std::invalid_argument(std::string("invalid ") + name + ": " + std::string(value));
    }
    return result;
}

void usage(std::ostream& output) {
    output << "Meridian 0.1.0 - OSM XML point store and spatial query CLI\n\n"
              "Usage:\n"
              "  meridian import <input.osm|input.xml> <new-database.mdb>\n"
              "  meridian inspect <database.mdb>\n"
              "  meridian bbox <database.mdb> <min-lat> <min-lon> <max-lat> <max-lon>\n"
              "  meridian radius <database.mdb> <latitude> <longitude> <radius-metres>\n"
              "  meridian knn <database.mdb> <latitude> <longitude> <count>\n";
}

void print_points(const std::vector<meridian::Point>& points) {
    std::cout << "id,latitude,longitude\n" << std::setprecision(12);
    for (const auto& point : points) {
        std::cout << point.id << ',' << point.latitude << ',' << point.longitude << '\n';
    }
    std::cerr << "matched " << points.size() << " point(s)\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::string_view(argv[1]) == "--help" || std::string_view(argv[1]) == "-h") {
        usage(std::cout);
        return argc < 2 ? 2 : 0;
    }

    try {
        const std::string_view command(argv[1]);
        if (command == "import") {
            if (argc != 4) {
                usage(std::cerr);
                return 2;
            }
            auto database = meridian::Database::import_osm_xml(argv[2]);
            database.save_new(argv[3]);
            std::cout << "Imported " << database.point_count() << " OSM node(s) into " << argv[3] << '\n';
            return 0;
        }
        if (command == "inspect") {
            if (argc != 3) {
                usage(std::cerr);
                return 2;
            }
            const auto database = meridian::Database::load(argv[2]);
            std::cout << "format: Meridian point database v1\npoints: " << database.point_count() << '\n';
            return 0;
        }
        if (command == "bbox") {
            if (argc != 7) {
                usage(std::cerr);
                return 2;
            }
            const auto database = meridian::Database::load(argv[2]);
            const meridian::BoundingBox box{parse_double(argv[3], "min-lat"), parse_double(argv[4], "min-lon"),
                                            parse_double(argv[5], "max-lat"), parse_double(argv[6], "max-lon")};
            print_points(database.query_bbox(box));
            return 0;
        }
        if (command == "radius") {
            if (argc != 6) {
                usage(std::cerr);
                return 2;
            }
            const auto database = meridian::Database::load(argv[2]);
            print_points(database.query_radius(parse_double(argv[3], "latitude"),
                                               parse_double(argv[4], "longitude"),
                                               parse_double(argv[5], "radius-metres")));
            return 0;
        }
        if (command == "knn") {
            if (argc != 6) {
                usage(std::cerr);
                return 2;
            }
            const auto database = meridian::Database::load(argv[2]);
            print_points(database.query_knn(parse_double(argv[3], "latitude"),
                                            parse_double(argv[4], "longitude"),
                                            parse_size(argv[5], "count")));
            return 0;
        }
        usage(std::cerr);
        std::cerr << "unknown command: " << command << '\n';
        return 2;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }
}
