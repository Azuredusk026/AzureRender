#include "render/CascadedShadow.hpp"

#include <cassert>
#include <cmath>
#include <limits>

namespace {
void checkCascadeFractions() {
    using azurerender::ShadowCascadeFractions;
    using Distances = std::array<float, 4>;
    ShadowCascadeFractions profile;
    auto rejected = [](auto action) {
        try { action(); } catch (const std::invalid_argument&) { return; }
        throw std::runtime_error("Invalid shadow cascade fractions were accepted");
    };
    for (const auto nearPlane : {.01F, .1F, .3F, 1.F, 10.F}) {
        for (const auto distance : {nearPlane * 1.5F, 80.F, 5000.F}) {
            for (const auto count : {2u, 4u}) {
                const auto result = profile.resolve(nearPlane, distance, count);
                for (unsigned i = 1; i < count; ++i) {
                    const float fraction = static_cast<float>(i) / static_cast<float>(count);
                    const float logarithmic = nearPlane * std::pow(distance / nearPlane, fraction);
                    const float uniform = nearPlane + (distance - nearPlane) * fraction;
                    const float expected = std::max(.65F * logarithmic + (1.F - .65F) * uniform, nearPlane);
                    if (result[i - 1] != expected) throw std::runtime_error("Default split changed");
                }
                if (result[count - 1] != distance || (count == 2 && (result[2] != 0 || result[3] != 0)))
                    throw std::runtime_error("Cascade count or range differs from the view");
            }
        }
    }
    const auto inherited = profile.resolve(1, 17, 4);
    profile.two = std::array<float, 1>{.375F};
    if (profile.resolve(1, 17, 2) != Distances{7, 17, 0, 0} || profile.resolve(1, 17, 4) != inherited)
        throw std::runtime_error("Single-tier cascade override changed a different tier");
    profile.four = std::array<float, 3>{.0625F, .25F, .5F};
    profile.validate(1, 17);
    if (profile.resolve(1, 17, 4) != Distances{2, 5, 9, 17} ||
        profile.resolve(1, 33, 4) != Distances{3, 9, 17, 33} || profile.resolve(1, 33, 0) != Distances{})
        throw std::runtime_error("Fractions must follow the active near and far planes");
    for (const auto count : {1u, 3u, 5u}) rejected([&]{ profile.resolve(1, 17, count); });
    rejected([&]{ profile.validate(1, std::nextafter(1.F, 2.F)); });
    rejected([&]{ profile.validate(1, std::numeric_limits<float>::infinity()); });
    for (float invalid : {0.F, 1.F, -1.F, std::numeric_limits<float>::infinity(),
                          std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::min()}) {
        profile.two = std::array<float, 1>{invalid};
        rejected([&]{ profile.validate(1, 17); });
    }
}
}

int main() {
    checkCascadeFractions();
    const auto splits = azurerender::computeCascadeSplits(0.1F, 100.0F, 4, 0.65F);
    assert(splits.size() == 4);
    assert(splits.front() > 0.1F);
    assert(splits.back() == 100.0F);
    for (std::size_t i = 1; i < splits.size(); ++i) assert(splits[i] > splits[i - 1]);
    const auto actual=azurerender::computeCascadeDepthFit(11.75F,50.F);
    const float blockerDepth=actual.eyeDistance-24.133231F;
    if(!(blockerDepth>actual.nearPlane&&blockerDepth<actual.farPlane))
        throw std::runtime_error("Upstream scene blocker must remain inside cascade depth");
    const auto ortho=azurerender::computeCascadeDepthFit(2.F,30.F);
    if(!(ortho.eyeDistance-25.F>ortho.nearPlane))
        throw std::runtime_error("A narrow orthographic receiver must retain a distant caster");
    const auto unchanged=azurerender::computeCascadeDepthFit(64.F,10.F);
    if(std::abs(unchanged.eyeDistance-128.1F)>1e-4F||std::abs(unchanged.farPlane-262.4F)>1e-4F)
        throw std::runtime_error("Existing wider depth coverage must be retained");
    for(float invalid:{-1.F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        bool rejected=false;try{(void)azurerender::computeCascadeDepthFit(2.F,invalid);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected)throw std::runtime_error("Invalid caster distance must be rejected");
    }
    for(float invalid:{0.F,-1.F,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::max()}){
        bool rejected=false;try{(void)azurerender::computeCascadeDepthFit(invalid,10.F);}catch(const std::invalid_argument&){rejected=true;}
        if(!rejected)throw std::runtime_error("Invalid or overflowing cascade radius must be rejected");
    }
    return 0;
}
