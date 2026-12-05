#pragma once
#include "render/IrradianceVolumeBinding.hpp"
#include <nlohmann/json.hpp>
namespace azurerender {
inline void to_json(nlohmann::json& j,const IrradianceVolumeBinding& binding){
    binding.validate();j={{"version",2},{"asset",binding.asset},{"intensity",binding.intensity},{"enabled",binding.enabled},
        {"sampling",{{"normalOffset",binding.sampling.normalOffset},{"jitterAmplitude",binding.sampling.jitterAmplitude},{"phase",binding.sampling.phase}}}};
    if(binding.sampling.pixelOrigin!=IrradianceQueryParameters::PixelOrigin::TopLeft
        ||binding.sampling.jitterSpace!=IrradianceQueryParameters::JitterSpace::World){
        j["version"]=3;
        j["sampling"]["pixelOrigin"]=binding.sampling.pixelOrigin==IrradianceQueryParameters::PixelOrigin::TopLeft?"top-left":"bottom-left";
        j["sampling"]["jitterSpace"]=binding.sampling.jitterSpace==IrradianceQueryParameters::JitterSpace::World?"world":"field";
    }
    if(!binding.variants.empty()){
        j["version"]=4;
        j.erase("asset");
        for(const auto& variant:binding.variants)
            j["variants"].push_back({{"activationNode",variant.activationNode},{"asset",variant.asset}});
    }
}
inline void from_json(const nlohmann::json& j,IrradianceVolumeBinding& binding){
    const auto version=j.value("version",0);
    if(version<1||version>4)throw std::invalid_argument("Unsupported irradiance volume binding version");
    if(version<4&&j.contains("variants"))throw std::invalid_argument("Irradiance variants require version 4");
    if(version==1&&j.contains("sampling"))throw std::invalid_argument("Irradiance sampling requires binding version 2");
    IrradianceVolumeBinding result;
    if(version==4){
        if(j.contains("asset")||!j.contains("variants")||!j.at("variants").is_array()||j.at("variants").empty())
            throw std::invalid_argument("Irradiance version 4 requires an exclusive grid list");
        for(const auto& variant:j.at("variants")){
            if(!variant.is_object()||!variant.contains("activationNode")||!variant.at("activationNode").is_string()
                ||!variant.contains("asset")||!variant.at("asset").is_string())
                throw std::invalid_argument("Invalid irradiance variant");
            result.variants.push_back({variant.at("activationNode").get<std::string>(),variant.at("asset").get<std::string>()});
        }
    }else result.asset=j.at("asset").get<std::string>();
    result.intensity=j.value("intensity",1.F);
    result.enabled=j.value("enabled",false);
    if(version==3&&(!j.contains("sampling")||!j.at("sampling").is_object()
        ||!j.at("sampling").contains("pixelOrigin")||!j.at("sampling").contains("jitterSpace")))
        throw std::invalid_argument("Irradiance binding version 3 requires explicit query frame policies");
    if(j.contains("sampling")){
        const auto& sampling=j.at("sampling");
        if(!sampling.is_object())throw std::invalid_argument("Irradiance sampling must be an object");
        result.sampling.normalOffset=sampling.value("normalOffset",0.F);
        result.sampling.jitterAmplitude=sampling.value("jitterAmplitude",0.F);
        result.sampling.phase=sampling.value("phase",0.F);
        if(version<3&&(sampling.contains("pixelOrigin")||sampling.contains("jitterSpace")))
            throw std::invalid_argument("Irradiance query frame requires binding version 3");
        if(version==3||sampling.contains("pixelOrigin")||sampling.contains("jitterSpace")){
            if(!sampling.contains("pixelOrigin")||!sampling.contains("jitterSpace")
                ||!sampling.at("pixelOrigin").is_string()||!sampling.at("jitterSpace").is_string())
                throw std::invalid_argument("Irradiance query frame policies must be strings");
            const auto origin=sampling.at("pixelOrigin").get<std::string>();
            const auto space=sampling.at("jitterSpace").get<std::string>();
            if(origin!="top-left"&&origin!="bottom-left")throw std::invalid_argument("Unknown irradiance pixel origin");
            if(space!="world"&&space!="field")throw std::invalid_argument("Unknown irradiance jitter space");
            result.sampling.pixelOrigin=origin=="top-left"?IrradianceQueryParameters::PixelOrigin::TopLeft:IrradianceQueryParameters::PixelOrigin::BottomLeft;
            result.sampling.jitterSpace=space=="world"?IrradianceQueryParameters::JitterSpace::World:IrradianceQueryParameters::JitterSpace::Field;
        }
    }
    result.validate();binding=std::move(result);
}
}
