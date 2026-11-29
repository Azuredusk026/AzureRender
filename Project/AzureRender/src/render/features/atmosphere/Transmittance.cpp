#include "Transmittance.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::atmosphere {
namespace {
constexpr unsigned integrationSteps = 256;
constexpr unsigned maxAxis = 1024;

bool inRange(double value, double low, double high) {
    return std::isfinite(value) && value >= low && value <= high;
}

void validateRay(const Medium& medium, RadialRay ray) {
    if (!inRange(ray.altitude, 0, medium.atmosphereHeight) || !inRange(ray.zenithCosine, -1, 1))
        throw std::invalid_argument("Atmosphere ray requires an in-shell altitude and a unit zenith cosine");
}

double horizonDistance(const Medium& medium, double altitude) {
    return std::sqrt(altitude * (2 * medium.groundRadius + altitude));
}

OpticalPath boundary(const Medium& medium, RadialRay ray) {
    const double r = medium.groundRadius + ray.altitude;
    const double rho = horizonDistance(medium, ray.altitude);
    const double b = r * ray.zenithCosine;
    if (ray.zenithCosine < -rho / r) {
        const double q = rho * rho;
        return {q / (-b + std::sqrt(std::max(0.0, b * b - q))), true};
    }
    const double q = (medium.atmosphereHeight - ray.altitude)
        * (2 * medium.groundRadius + medium.atmosphereHeight + ray.altitude);
    const double root = std::sqrt(b * b + q);
    return {b < 0 ? root - b : (q > 0 ? q / (root + b) : 0), false};
}

RadialRay fromCoordinates(const Medium& medium, double u, double v) {
    const double topHorizon = horizonDistance(medium, medium.atmosphereHeight);
    const double rho = v * topHorizon;
    const double r = std::hypot(medium.groundRadius, rho);
    const double h = v == 1 ? medium.atmosphereHeight : rho * rho / (r + medium.groundRadius);
    const double near = medium.atmosphereHeight - h;
    const double far = topHorizon + rho;
    const double d = near + u * (far - near);
    const double cosine = d == 0 ? 1 : (near * (2 * medium.groundRadius + medium.atmosphereHeight + h)
                                       - d * d) / (2 * r * d);
    return {h, std::clamp(cosine, -rho / r, 1.0)};
}

std::array<double, 2> coordinates(const Medium& medium, RadialRay ray, double distance) {
    const double topHorizon = horizonDistance(medium, medium.atmosphereHeight);
    const double rho = horizonDistance(medium, ray.altitude);
    const double near = medium.atmosphereHeight - ray.altitude;
    return {std::clamp((distance - near) / (topHorizon + rho - near), 0.0, 1.0), rho / topHorizon};
}

double altitudeAlong(const Medium& medium, RadialRay ray, double distance) {
    const double r = medium.groundRadius + ray.altitude;
    const double difference = ray.altitude * (2 * medium.groundRadius + ray.altitude)
        + distance * (2 * r * ray.zenithCosine + distance);
    const double radial = std::sqrt(medium.groundRadius * medium.groundRadius + difference);
    return std::max(0.0, difference / (radial + medium.groundRadius));
}

template<class Density>
double integrateReference(const Density& density, double a, double b, double va, double vm, double vb,
                          double estimate, double tolerance, unsigned depth) {
    const double m = .5 * (a + b);
    const double leftValue = density(.5 * (a + m));
    const double rightValue = density(.5 * (m + b));
    const double left = (m - a) * (va + 4 * leftValue + vm) / 6;
    const double right = (b - m) * (vm + 4 * rightValue + vb) / 6;
    const double improvement = left + right - estimate;
    if (depth == 0 || std::abs(improvement) <= 15 * tolerance)
        return left + right + improvement / 15;
    return integrateReference(density, a, m, va, leftValue, vm, left, tolerance / 2, depth - 1)
         + integrateReference(density, m, b, vm, rightValue, vb, right, tolerance / 2, depth - 1);
}

double profileDensity(double h,double scale,double maximum) {
    const double t=std::clamp((h-.9*maximum)/(.1*maximum),0.,1.);
    return std::exp(-h/scale)*(1.-t*t*(3.-2.*t));
}
double referenceColumn(const Medium& medium, RadialRay ray, double distance, double scale, double maximum) {
    const auto density = [&](double s) { return profileDensity(altitudeAlong(medium,ray,s),scale,maximum); };
    const double first = density(0), middle = density(distance * .5), last = density(distance);
    const double estimate = distance * (first + 4 * middle + last) / 6;
    return integrateReference(density, 0, distance, first, middle, last, estimate, 1e-6, 24);
}

Rgb opticalDepth(const Medium& medium, double rayleighColumn, double mieColumn) {
    Rgb result{};
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = medium.rayleigh[i] * rayleighColumn + medium.mieExtinction * mieColumn;
    return result;
}

std::array<float, 4> integrateTexel(const Medium& medium, RadialRay ray) {
    const double step = boundary(medium, ray).distance / integrationSteps;
    double rayleigh = 0, mie = 0;
    for (unsigned i = 0; i < integrationSteps; ++i) {
        const double h = altitudeAlong(medium, ray, (i + .5) * step);
        rayleigh += profileDensity(h,medium.rayleighHeight,medium.rayleighMaximumAltitude);
        mie += profileDensity(h,medium.mieHeight,medium.mieMaximumAltitude);
    }
    const auto depth = opticalDepth(medium, rayleigh * step, mie * step);
    return {static_cast<float>(std::exp(-depth[0])), static_cast<float>(std::exp(-depth[1])),
            static_cast<float>(std::exp(-depth[2])), 1.F};
}
}

void Medium::validate() const {
    if (!inRange(groundRadius, 1, 1e9) || !inRange(atmosphereHeight, 1, groundRadius)
        || !inRange(rayleighMaximumAltitude,1,1e9) || !inRange(mieMaximumAltitude,1,1e9)
        || !inRange(rayleighHeight, 1, 1e9) || !inRange(mieHeight, 1, 1e9)
        || !inRange(mieExtinction, 0, 1) || !inRange(mieScattering, 0, mieExtinction)
        || std::any_of(rayleigh.begin(), rayleigh.end(), [](double c) { return !inRange(c, 0, 1); }))
        throw std::invalid_argument("Atmosphere medium contains an invalid radius, scale height or coefficient");
}

OpticalPath opticalPath(const Medium& medium, RadialRay ray) {
    medium.validate();
    validateRay(medium, ray);
    return boundary(medium, ray);
}

OpticalReference referenceTransmittance(const Medium& medium, RadialRay ray) {
    const auto path = opticalPath(medium, ray);
    const auto depth = opticalDepth(medium, referenceColumn(medium, ray, path.distance, medium.rayleighHeight,medium.rayleighMaximumAltitude),
                                   referenceColumn(medium, ray, path.distance, medium.mieHeight,medium.mieMaximumAltitude));
    return {path.distance, path.ground, depth, {std::exp(-depth[0]), std::exp(-depth[1]), std::exp(-depth[2])}};
}

std::array<double, 2> transmittanceCoordinates(const Medium& medium, RadialRay ray) {
    const auto path = opticalPath(medium, ray);
    if (path.ground) throw std::invalid_argument("Ground-blocked rays have no transmittance texture coordinate");
    return coordinates(medium, ray, path.distance);
}

RadialRay transmittanceRay(const Medium& medium, double u, double v) {
    medium.validate();
    if (!inRange(u, 0, 1) || !inRange(v, 0, 1)) throw std::invalid_argument("Atmosphere coordinates must be in [0,1]");
    return fromCoordinates(medium, u, v);
}

TransmittanceLut generateTransmittanceLut(const Medium& medium, std::uint32_t width, std::uint32_t height) {
    medium.validate();
    if (width < 2 || width > maxAxis || height < 2 || height > maxAxis)
        throw std::invalid_argument("Atmosphere LUT axes must be between 2 and 1024");
    TransmittanceLut table{medium, width, height, {}};
    table.texels.reserve(static_cast<std::size_t>(width) * height);
    for (std::uint32_t y = 0; y < height; ++y)
        for (std::uint32_t x = 0; x < width; ++x)
            table.texels.push_back(integrateTexel(medium, fromCoordinates(medium, double(x) / (width - 1),
                                                                        double(y) / (height - 1))));
    return table;
}

Rgb sampleToSpace(const TransmittanceLut& table, RadialRay ray) {
    const auto path = opticalPath(table.medium, ray);
    if (table.width < 2 || table.height < 2 || table.texels.size() != std::size_t(table.width) * table.height)
        throw std::invalid_argument("Atmosphere LUT storage does not match its dimensions");
    if (path.ground) return {};
    const auto uv = coordinates(table.medium, ray, path.distance);
    const double x = uv[0] * (table.width - 1), y = uv[1] * (table.height - 1);
    const auto i = static_cast<std::uint32_t>(x), j = static_cast<std::uint32_t>(y);
    const auto p = std::min(i + 1, table.width - 1), q = std::min(j + 1, table.height - 1);
    const auto& a = table.texels[j * table.width + i];
    const auto& b = table.texels[j * table.width + p];
    const auto& c = table.texels[q * table.width + i];
    const auto& d = table.texels[q * table.width + p];
    Rgb result{};
    for (std::size_t k = 0; k < result.size(); ++k) {
        const double low = a[k] + (b[k] - a[k]) * (x - i);
        const double high = c[k] + (d[k] - c[k]) * (x - i);
        result[k] = low + (high - low) * (y - j);
    }
    return result;
}

}  // namespace azurerender::atmosphere
