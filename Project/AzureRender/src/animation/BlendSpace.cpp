#include "animation/BlendSpace.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>
#include <nlohmann/json.hpp>

namespace azurerender {
namespace {
using Point = BlendSpace::Point;

double area(const Point& a, const Point& b, const Point& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

double number(const nlohmann::json& row, const char* key) {
    const auto& value = row.at(key);
    if (!value.is_number() || !std::isfinite(value.get<double>()))
        throw std::invalid_argument(std::string("Invalid blend space sample: ") + key);
    return value.get<double>();
}
}

BlendSpace::BlendSpace(const nlohmann::json& document)
    : x_(document.at("x").get<std::string>()), y_(document.value("y", std::string())) {
    if (x_.empty() || (document.contains("y") && (y_.empty() || y_ == x_)))
        throw std::invalid_argument("Blend space axes must be distinct parameter names");
    const auto& rows = document.at("samples");
    if (!rows.is_array() || rows.size() < (y_.empty() ? 2u : 3u) || rows.size() > 32)
        throw std::invalid_argument("Expected two to 32 blend samples, at least three for two axes");
    for (const auto& row : rows) {
        const auto& clip = row.at("clip");
        if (!clip.is_number_integer() || clip.get<std::int64_t>() < 0 ||
            clip.get<std::uint64_t>() > UINT32_MAX || row.contains("y") != !y_.empty())
            throw std::invalid_argument("Invalid blend space clip or sample dimension");
        Point point{number(row, "x"), y_.empty() ? 0 : number(row, "y"), clip.get<std::uint32_t>(),
                    number(row, "duration"), row.contains("phaseOffset") ? number(row, "phaseOffset") : 0};
        // Keep authored and runtime axes in the same float domain for exact knot hits.
        if (std::abs(point.x) > std::numeric_limits<float>::max() ||
            std::abs(point.y) > std::numeric_limits<float>::max() ||
            point.duration < .01 || point.duration > 600 || point.phaseOffset < 0 || point.phaseOffset >= 1)
            throw std::invalid_argument("Invalid blend space coordinate, duration or phase offset");
        point.x = static_cast<float>(point.x);
        point.y = static_cast<float>(point.y);
        points_.push_back(point);
    }
    std::sort(points_.begin(), points_.end(), [](const Point& a, const Point& b) {
        return std::tie(a.x, a.y) < std::tie(b.x, b.y);
    });
    for (std::size_t i = 1; i < points_.size(); ++i)
        if (points_[i - 1].x == points_[i].x && points_[i - 1].y == points_[i].y)
            throw std::invalid_argument("Duplicate blend space coordinate");
    if (!y_.empty()) triangulate();
}

void BlendSpace::triangulate() {
    // In lexicographic order each new point lies outside the existing hull.
    // Join only the visible boundary edges. Interior edges cancel in pairs.
    using Edge = std::pair<std::size_t, std::size_t>;
    std::map<Edge, Edge> hull;
    const auto add = [&](std::size_t a, std::size_t b, std::size_t c) {
        if (area(points_[a], points_[b], points_[c]) < 0) std::swap(a, b);
        triangles_.push_back({a, b, c});
        for (const Edge edge : {Edge{a,b}, Edge{b,c}, Edge{c,a}}) {
            const Edge key = std::minmax(edge.first, edge.second);
            if (!hull.erase(key)) hull.emplace(key, edge);
        }
    };
    std::size_t end = 2;
    while (end < points_.size() && area(points_[0], points_[1], points_[end]) == 0) ++end;
    if (end == points_.size()) throw std::invalid_argument("Collinear two-dimensional blend space");
    for (std::size_t i = 1; i < end; ++i) add(i - 1, i, end);
    for (std::size_t i = end + 1; i < points_.size(); ++i) {
        std::vector<Edge> visible;
        for (const auto& entry : hull) {
            const auto& edge = entry.second;
            if (area(points_[edge.first], points_[edge.second], points_[i]) < 0)
                visible.push_back(edge);
        }
        if (visible.empty()) throw std::invalid_argument("Degenerate blend space boundary");
        for (const auto& edge : visible) add(edge.first, edge.second, i);
    }
}

std::vector<BlendSpace::Contribution> BlendSpace::evaluate(double x, double y) const {
    if (!std::isfinite(x) || !std::isfinite(y))
        throw std::invalid_argument("Expected finite blend space input");
    if (y_.empty()) {
        const auto high = std::lower_bound(points_.begin(), points_.end(), x,
            [](const Point& point, double value) { return point.x < value; });
        if (high == points_.end()) return {{points_.size() - 1, 1}};
        const auto i = static_cast<std::size_t>(high - points_.begin());
        if (i == 0 || high->x == x) return {{i, 1}};
        const double t = (x - points_[i - 1].x) / (high->x - points_[i - 1].x);
        return {{i - 1, 1 - t}, {i, t}};
    }
    const Point query{x, y, 0, 0, 0};
    std::vector<Contribution> nearest;
    double best = std::numeric_limits<double>::infinity();
    for (const auto& tri : triangles_) {
        const auto& a = points_[tri[0]];
        const auto& b = points_[tri[1]];
        const auto& c = points_[tri[2]];
        const double u = area(b, c, query), v = area(c, a, query), w = area(a, b, query);
        if (u >= 0 && v >= 0 && w >= 0) {
            const double total = u + v + w;
            return {{tri[0], u / total}, {tri[1], v / total}, {tri[2], w / total}};
        }
        // Outside the hull the nearest point necessarily belongs to an edge.
        for (int i = 0; i < 3; ++i) {
            const auto ia = tri[i], ib = tri[(i + 1) % 3];
            const auto& p = points_[ia];
            const double dx = points_[ib].x - p.x, dy = points_[ib].y - p.y;
            const double t = std::clamp(((x - p.x) * dx + (y - p.y) * dy) / (dx * dx + dy * dy), 0., 1.);
            const double ex = x - p.x - dx * t, ey = y - p.y - dy * t;
            const double distance = ex * ex + ey * ey;
            if (distance < best) {
                nearest = {{ia, 1 - t}, {ib, t}};
                best = distance;
            }
        }
    }
    return nearest;
}

}
