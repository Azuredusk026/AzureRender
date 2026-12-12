#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json_fwd.hpp>

namespace azurerender {

// The point cloud and triangle indices are compiled once when the graph loads.
class BlendSpace {
public:
    struct Point {
        double x, y;
        std::uint32_t clip;
        double duration, phaseOffset;
    };
    struct Contribution {
        std::size_t index;
        double weight;
    };

    explicit BlendSpace(const nlohmann::json& document);
    std::vector<Contribution> evaluate(double x, double y) const;
    const Point& point(std::size_t index) const { return points_.at(index); }
    const std::string& xAxis() const { return x_; }
    const std::string& yAxis() const { return y_; }

private:
    void triangulate();
    std::string x_, y_;
    std::vector<Point> points_;
    std::vector<std::array<std::size_t, 3>> triangles_;
};

}
