#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace azurerender::cloth {
using Point = std::array<double, 3>;
using Triangle = std::array<unsigned, 3>;
inline Point diff(Point a, Point b) {
    for (unsigned i = 0; i < 3; ++i)
        a[i] -= b[i];
    return a;
}
inline Point scaled(Point a, double s) {
    for (double &v : a)
        v *= s;
    return a;
}
inline double dot(Point a, Point b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Point cross(Point a, Point b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline double norm(Point a) { return std::sqrt(dot(a, a)); }

struct Edge {
    unsigned a, b;
};
struct Contact {
    unsigned particle;
    Triangle support;
};
struct Policy {
    double gap = .0005, reach = .008, limit = .008;
    double edgeCompliance = 1.e-6, contactCompliance = 1.e-7;
    unsigned iterations = 32;
};
struct Result {
    std::vector<Point> positions;
    unsigned active = 0;
    double residual = 0;
};

// Kinematic support triangles may belong to another garment or to a pinned
// region of the same welded mesh. Each frame owns its constraint multipliers.
inline Result project(const std::vector<Point> &posed, const std::vector<double> &mobility,
                      const std::vector<Edge> &edges, const std::vector<Contact> &contacts, double dt,
                      const Policy &cfg = {}) {
    if (posed.size() != mobility.size() || posed.empty() || !cfg.iterations || cfg.iterations > 256 ||
        !(dt > 0 && dt <= 1 && cfg.gap >= 0 && cfg.gap < cfg.reach && cfg.limit > 0 &&
          std::isfinite(cfg.reach + cfg.limit + cfg.edgeCompliance + cfg.contactCompliance) &&
          cfg.edgeCompliance >= 0 && cfg.contactCompliance >= 0))
        throw std::invalid_argument("Invalid cloth constraint domain");
    for (size_t i = 0; i < posed.size(); ++i)
        if (!(mobility[i] >= 0 && mobility[i] <= 1) || !std::isfinite(dot(posed[i], posed[i])))
            throw std::invalid_argument("Non-finite cloth pose or inverse mass");
    struct Plane {
        unsigned vertex;
        Point axis;
        double target, lambda;
    };
    std::vector<Plane> planes;
    for (const auto &c : contacts) {
        const auto v = c.particle;
        const auto [i, j, k] = c.support;
        if (v >= posed.size() || i >= posed.size() || j >= posed.size() || k >= posed.size() ||
            !mobility[v] || mobility[i] || mobility[j] || mobility[k])
            throw std::invalid_argument("Contact requires disjoint kinematic support");
        Point u = diff(posed[j], posed[i]), w = diff(posed[k], posed[i]);
        Point n = cross(u, w);
        const double area = norm(n);
        if (area < 1.e-12)
            continue;
        n = scaled(n, 1 / area);
        const auto d = diff(posed[v], posed[i]);
        const double z = dot(n, d);
        if (z < -cfg.reach || z >= cfg.reach)
            continue;
        const double a = dot(cross(d, w), n) / area, b = dot(cross(u, d), n) / area;
        if (a < 0 || b < 0 || a + b > 1)
            continue;
        planes.push_back({v, n, dot(posed[i], n) + cfg.gap, 0});
    }
    std::vector<double> lengths, lambda(edges.size());
    for (auto e : edges) {
        if (e.a >= posed.size() || e.b >= posed.size() || e.a == e.b)
            throw std::invalid_argument("Invalid cloth edge");
        lengths.push_back(norm(diff(posed[e.a], posed[e.b])));
    }
    Result result{posed};
    auto &p = result.positions;
    const double ae = cfg.edgeCompliance / (dt * dt), ac = cfg.contactCompliance / (dt * dt);
    for (unsigned pass = 0; pass < cfg.iterations; ++pass) {
        for (auto &c : planes) {
            double &l = c.lambda;
            const double inv = mobility[c.vertex];
            const double next = std::max(0., l + (c.target - dot(c.axis, p[c.vertex]) - ac * l) / (inv + ac));
            p[c.vertex] = diff(p[c.vertex], scaled(c.axis, inv * (l - next)));
            l = next;
        }
        for (size_t t = 0; t < edges.size(); ++t) {
            const size_t q = pass % 2 ? edges.size() - 1 - t : t;
            auto [i, j] = edges[q];
            const double weight = mobility[i] + mobility[j];
            if (!weight)
                continue;
            Point d = diff(p[i], p[j]);
            const double r = norm(d);
            if (r < 1.e-10)
                continue;
            const double dl = (lengths[q] - r - ae * lambda[q]) / (weight + ae);
            lambda[q] += dl;
            p[i] = diff(p[i], scaled(d, -mobility[i] * dl / r));
            p[j] = diff(p[j], scaled(d, mobility[j] * dl / r));
        }
        for (size_t i = 0; i < p.size(); ++i)
            if (mobility[i]) {
                auto delta = diff(p[i], posed[i]);
                const double length = norm(delta);
                if (!std::isfinite(length))
                    throw std::runtime_error("Cloth projection diverged");
                if (length > cfg.limit)
                    p[i] = diff(posed[i], scaled(delta, -cfg.limit / length));
            }
    }
    for (const auto &c : planes) {
        if (c.lambda > 0)
            ++result.active;
        result.residual = std::max(result.residual, c.target - dot(c.axis, p[c.vertex]));
    }
    return result;
}
} // namespace azurerender::cloth
