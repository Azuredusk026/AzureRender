#pragma once
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>
#include "render/IrradianceQuery.hpp"
namespace azurerender {
struct IrradianceVolumeBinding {
    struct Variant {
        std::string activationNode,asset;
        bool operator==(const Variant& other) const {
            return activationNode==other.activationNode && asset==other.asset;
        }
    };
    std::string asset;
    float intensity=1;
    bool enabled=false;
    IrradianceQueryParameters sampling;
    std::vector<Variant> variants;

    // No match or overlapping activation leaves the environment in control.
    template<class IsVisible> std::size_t select(IsVisible visible) const {
        auto selected=variants.size();
        if(enabled)for(std::size_t i=0;i<variants.size();++i)if(visible(variants[i].activationNode)){
            if(selected!=variants.size())return variants.size();
            selected=i;
        }
        return selected;
    }
    void validate() const {
        sampling.validate();
        if(!std::isfinite(intensity)||intensity<0||(enabled&&asset.empty()&&variants.empty())
            ||(!asset.empty()&&!variants.empty()))
            throw std::invalid_argument("Invalid irradiance volume binding");
        for(std::size_t i=0;i<variants.size();++i){
            const auto& variant=variants[i];
            if(variant.asset.empty()||variant.activationNode.empty())
                throw std::invalid_argument("Irradiance variants require a grid and an activation node");
            for(std::size_t j=0;j<i;++j)if(variants[j].activationNode==variant.activationNode)
                throw std::invalid_argument("Duplicate irradiance activation node");
        }
    }
};
}
