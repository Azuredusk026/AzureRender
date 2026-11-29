#include "CloudMedium.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace azurerender::clouds {
DensityGrid::DensityGrid(std::array<unsigned,3> dimensions, std::vector<float> density)
    : dimensions_(dimensions), density_(std::move(density)) {
    std::size_t elementCount=1;
    for (const auto dimension:dimensions_) {
        if (!dimension || elementCount>std::numeric_limits<std::size_t>::max()/dimension)
            throw std::invalid_argument("Invalid cloud density grid dimensions");
        elementCount*=dimension;
    }
    if (density_.size()!=elementCount || std::any_of(density_.begin(),density_.end(),[](float value) {
        return !std::isfinite(value) || value<0 || value>1;
    })) throw std::invalid_argument("Invalid cloud density grid samples");
}

float DensityGrid::sample(Vector3 coordinate) const noexcept {
    std::array<unsigned,3> lower{}, upper{};
    Vector3 weight{};
    for (unsigned axis=0;axis<3;++axis) {
        if (!(coordinate[axis]>=0 && coordinate[axis]<=1)) return 0;
        const double position=double(coordinate[axis])*(dimensions_[axis]-1);
        lower[axis]=static_cast<unsigned>(position);
        upper[axis]=std::min(lower[axis]+1,dimensions_[axis]-1);
        weight[axis]=static_cast<float>(position-lower[axis]);
    }
    const auto row=[&](unsigned y,unsigned z) {
        const std::size_t offset=(std::size_t(z)*dimensions_[1]+y)*dimensions_[0];
        return std::lerp(density_[offset+lower[0]],density_[offset+upper[0]],weight[0]);
    };
    const auto front=std::lerp(row(lower[1],lower[2]),row(upper[1],lower[2]),weight[1]);
    const auto back=std::lerp(row(lower[1],upper[2]),row(upper[1],upper[2]),weight[1]);
    return std::lerp(front,back,weight[2]);
}

Transport march(const DensityGrid& density,const Bounds& bounds,const Ray& ray,const MarchSettings& settings) {
    const double directionLength=std::hypot(double(ray.direction[0]),double(ray.direction[1]),double(ray.direction[2]));
    if (!(directionLength>0) || !std::isfinite(directionLength) || !(ray.sceneDistance>=0)
        || !std::isfinite(settings.extinction) || settings.extinction<0
        || !std::isfinite(settings.stepLength) || !(settings.stepLength>0) || !settings.maxSteps)
        throw std::invalid_argument("Invalid cloud ray or march settings");

    std::array<double,3> direction{}, span{};
    for (unsigned axis=0;axis<3;++axis) {
        span[axis]=double(bounds.maximum[axis])-bounds.minimum[axis];
        if (!(span[axis]>0) || !std::isfinite(span[axis]) || !std::isfinite(ray.origin[axis])
            || !std::isfinite(settings.sourceRadiance[axis]) || settings.sourceRadiance[axis]<0)
            throw std::invalid_argument("Invalid cloud bounds, origin or source radiance");
        direction[axis]=ray.direction[axis]/directionLength;
    }

    double front=0,back=ray.sceneDistance;
    for (unsigned axis=0;axis<3;++axis) {
        const double low=double(bounds.minimum[axis])-ray.origin[axis];
        const double high=double(bounds.maximum[axis])-ray.origin[axis];
        if (direction[axis]==0) {
            if (low>0 || high<0) return {};
            continue;
        }
        const double first=low/direction[axis];
        const double second=high/direction[axis];
        front=std::max(front,std::min(first,second));
        back=std::min(back,std::max(first,second));
        if (!(front<back)) return {};
    }
    if (!(front<back) || settings.extinction==0) return {};

    const double length=back-front;
    const auto steps=static_cast<unsigned>(std::min<double>(settings.maxSteps,std::ceil(length/settings.stepLength)));
    const double step=length/steps;
    double depth=0;
    for (unsigned index=0;index<steps;++index) {
        const double distance=front+(index+.5)*step;
        Vector3 coordinate{};
        for (unsigned axis=0;axis<3;++axis) {
            const double local=std::fma(direction[axis],distance,double(ray.origin[axis])-bounds.minimum[axis]);
            coordinate[axis]=static_cast<float>(std::clamp(local/span[axis],0.0,1.0));
        }
        depth+=density.sample(coordinate)*settings.extinction*step;
    }

    Transport result;
    result.transmittance=static_cast<float>(std::exp(-depth));
    const double scattered=-std::expm1(-depth);
    for (unsigned axis=0;axis<3;++axis)
        result.radiance[axis]=static_cast<float>(settings.sourceRadiance[axis]*scattered);
    return result;
}
}
