#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

namespace meridian {

struct Point {
    std::uint64_t id;
    double latitude;
    double longitude;
};

struct BoundingBox {
    double min_latitude;
    double min_longitude;
    double max_latitude;
    double max_longitude;
};

class Database {
public:
    Database();
    ~Database();
    Database(Database&&) noexcept;
    Database& operator=(Database&&) noexcept;
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    static Database import_osm_xml(const std::filesystem::path& path);
    static Database load(const std::filesystem::path& path);

    void save_new(const std::filesystem::path& path) const;
    std::size_t point_count() const noexcept;
    std::vector<Point> query_bbox(const BoundingBox& box) const;
    std::vector<Point> query_radius(double latitude, double longitude, double radius_m) const;
    std::vector<Point> query_knn(double latitude, double longitude, std::size_t count) const;

private:
    struct Index;
    explicit Database(std::vector<Point> points);
    void rebuild_index();

    std::vector<Point> points_;
    std::unique_ptr<Index> index_;
};

double haversine_distance_m(double lat1, double lon1, double lat2, double lon2);
bool valid_coordinate(double latitude, double longitude) noexcept;
bool valid_bbox(const BoundingBox& box) noexcept;

} // namespace meridian
