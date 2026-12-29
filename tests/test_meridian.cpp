#include "meridian/meridian.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::filesystem::path unique_path(const char* suffix) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           (std::string("meridian-test-") + std::to_string(stamp) + suffix);
}

void test_geometry_and_queries() {
    const auto osm_path = unique_path(".osm");
    const auto db_path = unique_path(".mdb");
    {
        std::ofstream output(osm_path);
        output << "<?xml version='1.0'?><osm>"
                  "<node lon='77.5946' id='3' lat='12.9716'/>"
                  "<node id=\"1\" lat=\"12.9716\" lon=\"77.5946\"></node>"
                  "<node id=\"2\" lat=\"12.9816\" lon=\"77.5946\"/>"
                  "<way id=\"50\"/>"
                  "</osm>";
    }
    auto database = meridian::Database::import_osm_xml(osm_path);
    require(database.point_count() == 3, "import must include nodes and ignore other OSM elements");
    require(database.query_bbox({12.9716, 77.5946, 12.9716, 77.5946}).size() == 2,
            "point bbox must include inclusive boundary matches");

    const auto radius_result = database.query_radius(12.9716, 77.5946, 1.0);
    require(radius_result.size() == 2, "zero-distance points must match the radius");
    require(radius_result[0].id == 1 && radius_result[1].id == 3,
            "radius query must order equal distances by ID");
    require(database.query_knn(12.9716, 77.5946, 2).size() == 2, "k-NN must cap result count");
    require(database.query_knn(12.9716, 77.5946, 0).empty(), "k-NN with k=0 must be empty");
    require(meridian::haversine_distance_m(0, 0, 0, 1) > 111000.0 &&
                meridian::haversine_distance_m(0, 0, 0, 1) < 112000.0,
            "Haversine result should be in metres");

    database.save_new(db_path);
    auto restored = meridian::Database::load(db_path);
    require(restored.point_count() == database.point_count(), "persistent database must reopen");
    require(restored.query_bbox({12.97, 77.59, 12.99, 77.60}).size() == 3,
            "reopened database must support indexed queries");

    bool refused_overwrite = false;
    try {
        restored.save_new(db_path);
    } catch (const std::runtime_error&) {
        refused_overwrite = true;
    }
    require(refused_overwrite, "save_new must not overwrite an existing file");
    std::filesystem::remove(osm_path);
    std::filesystem::remove(db_path);
}

void test_invalid_inputs_and_integrity() {
    const auto osm_path = unique_path(".osm");
    const auto db_path = unique_path(".mdb");
    const auto corrupt_path = unique_path(".bad");
    {
        std::ofstream output(osm_path);
        output << "<osm><node id='x' lat='1' lon='2'/></osm>";
    }
    bool malformed_rejected = false;
    try {
        (void)meridian::Database::import_osm_xml(osm_path);
    } catch (const std::runtime_error&) {
        malformed_rejected = true;
    }
    require(malformed_rejected, "malformed node identifiers must fail import");

    bool bbox_rejected = false;
    try {
        meridian::Database empty;
        (void)empty.query_bbox({2, 0, 1, 1});
    } catch (const std::invalid_argument&) {
        bbox_rejected = true;
    }
    require(bbox_rejected, "inverted bbox must be rejected");

    bool radius_rejected = false;
    try {
        meridian::Database empty;
        (void)empty.query_radius(0, 0, -1);
    } catch (const std::invalid_argument&) {
        radius_rejected = true;
    }
    require(radius_rejected, "negative radius must be rejected");

    meridian::Database empty;
    empty.save_new(db_path);
    {
        std::ifstream source(db_path, std::ios::binary);
        std::ofstream target(corrupt_path, std::ios::binary);
        target << source.rdbuf();
        target.seekp(-1, std::ios::end);
        target.put('X');
    }
    bool checksum_rejected = false;
    try {
        (void)meridian::Database::load(corrupt_path);
    } catch (const std::runtime_error&) {
        checksum_rejected = true;
    }
    require(checksum_rejected, "corrupt checksum must be rejected");
    std::filesystem::remove(osm_path);
    std::filesystem::remove(db_path);
    std::filesystem::remove(corrupt_path);
}

void test_empty_and_antimeridian() {
    meridian::Database empty;
    require(empty.query_bbox({-1, -1, 1, 1}).empty(), "empty database query must return no matches");

    const auto osm_path = unique_path(".osm");
    {
        std::ofstream output(osm_path);
        output << "<osm><node id='7' lat='0' lon='179.9'/>"
                  "<node id='8' lat='0' lon='-179.9'/></osm>";
    }
    const auto database = meridian::Database::import_osm_xml(osm_path);
    require(database.query_radius(0, 180, 30000).size() == 2,
            "radius query must cross the antimeridian");
    require(database.query_radius(0, 0, 20015000).size() == 2,
            "radius spanning the globe must return all points");
    std::filesystem::remove(osm_path);
}

void test_packed_tree_against_reference() {
    const auto osm_path = unique_path(".osm");
    {
        std::ofstream output(osm_path);
        output << "<osm>";
        for (std::uint64_t id = 1; id <= 1200; ++id) {
            const double latitude = static_cast<double>(id / 100) / 10000.0;
            const double longitude = static_cast<double>(id % 100) / 10000.0;
            output << "<node id='" << id << "' lat='" << latitude << "' lon='" << longitude << "'/>";
        }
        output << "</osm>";
    }
    const auto database = meridian::Database::import_osm_xml(osm_path);
    const meridian::BoundingBox box{0.04, 0.002, 0.08, 0.007};
    const auto actual = database.query_bbox(box);
    std::vector<std::uint64_t> expected;
    for (std::uint64_t id = 1; id <= 1200; ++id) {
        const double latitude = static_cast<double>(id / 100) / 10000.0;
        const double longitude = static_cast<double>(id % 100) / 10000.0;
        if (latitude >= box.min_latitude && latitude <= box.max_latitude &&
            longitude >= box.min_longitude && longitude <= box.max_longitude) {
            expected.push_back(id);
        }
    }
    require(actual.size() == expected.size(), "multi-level packed tree result count must match brute force");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        require(actual[i].id == expected[i], "multi-level packed tree results must match brute force");
    }
    std::filesystem::remove(osm_path);
}

void test_radius_against_brute_force() {
    const auto osm_path = unique_path(".osm");
    {
        std::ofstream output(osm_path);
        output << std::setprecision(12) << "<osm>";
        for (std::uint64_t id = 1; id <= 1200; ++id) {
            const double latitude = 55.0 + static_cast<double>(id % 101) / 10.0;
            const double longitude = static_cast<double>((id * 37) % 1001) / 20.0 - 25.0;
            output << "<node id='" << id << "' lat='" << latitude << "' lon='" << longitude << "'/>";
        }
        output << "</osm>";
    }
    const auto database = meridian::Database::import_osm_xml(osm_path);
    constexpr double center_latitude = 60.0;
    constexpr double center_longitude = 0.0;
    constexpr double radius_m = 1110000.0;
    const auto actual = database.query_radius(center_latitude, center_longitude, radius_m);

    std::vector<std::pair<double, std::uint64_t>> expected;
    const auto all_points = database.query_bbox({-90.0, -180.0, 90.0, 180.0});
    for (const auto& point : all_points) {
        const double distance = meridian::haversine_distance_m(
            center_latitude, center_longitude, point.latitude, point.longitude);
        if (distance <= radius_m) {
            expected.emplace_back(distance, point.id);
        }
    }
    std::sort(expected.begin(), expected.end());
    require(actual.size() == expected.size(), "radius query must match brute-force Haversine result count");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        require(actual[i].id == expected[i].second, "radius query must match brute-force ordered results");
    }
    std::filesystem::remove(osm_path);
}

} // namespace

int main() {
    try {
        test_geometry_and_queries();
        test_invalid_inputs_and_integrity();
        test_empty_and_antimeridian();
        test_packed_tree_against_reference();
        test_radius_against_brute_force();
        std::cout << "All Meridian tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return 1;
    }
}
