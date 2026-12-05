#pragma once
#include "ecs/LightShape.hpp"
#include <nlohmann/json.hpp>
namespace azurerender {
inline void to_json(nlohmann::json& value,const LightShape::CharacterResponse& response) {
    if(response.schemaVersion==5) {
        response.validate();value={{"schemaVersion",5},{"composition","material-rim"},
            {"width",response.rimWidth},{"surfaceTint",response.rimSurfaceTint}};return;
    }
    if(response.schemaVersion==4) {
        response.validate();const bool rim=response.specialMode==LightShape::CharacterResponse::SpecialMode::ScreenRim;
        value={{"schemaVersion",4},{"composition",rim?"screen-rim":"specular-only"}};
        if(rim){value["offsetScale"]=response.rimOffsetScale;value["surfaceTint"]=response.rimSurfaceTint;}
        return;
    }
    if(response.schemaVersion==3) {
        response.validate();value={{"schemaVersion",3},{"composition","color-blend"},{"strength",response.strength},
            {"facingWeight",response.facingWeight},{"projectedDistance",response.projectedDistance},{"order",response.order}};return;
    }
    response.validate();value={{"schemaVersion",response.schemaVersion},{"diffuseFloor",response.diffuseFloor},{"compression",response.compression}};
    if(response.schemaVersion==2)value["linearLength"]=response.linearLength;
}
inline void from_json(const nlohmann::json& value,LightShape::CharacterResponse& response) {
    if(value.is_object()&&value.contains("schemaVersion")&&value["schemaVersion"].is_number_integer()&&value["schemaVersion"]==5) {
        if(value.size()!=4||!value.contains("composition")||value["composition"]!="material-rim")
            throw std::invalid_argument("Invalid material rim fields");
        for(const auto& [field,maximum]:{std::pair{"width",16.0},std::pair{"surfaceTint",1.0}}) {
            if(!value.contains(field)||!value[field].is_number())throw std::invalid_argument("Missing material rim field");
            const auto number=value[field].get<double>();
            if(!std::isfinite(number)||number<0||number>maximum)throw std::invalid_argument("Invalid material rim range");
        }
        response={};response.present=true;response.schemaVersion=5;
        response.specialMode=LightShape::CharacterResponse::SpecialMode::MaterialRim;
        response.rimWidth=value["width"].get<float>();response.rimSurfaceTint=value["surfaceTint"].get<float>();
        response.validate();return;
    }
    if(value.is_object()&&value.contains("schemaVersion")&&value["schemaVersion"].is_number_integer()&&value["schemaVersion"]==4) {
        if(!value.contains("composition")||!value["composition"].is_string())throw std::invalid_argument("Missing special character light composition");
        const bool rim=value["composition"]=="screen-rim";
        if((!rim&&value["composition"]!="specular-only")||value.size()!=(rim?4U:2U))
            throw std::invalid_argument("Invalid special character light fields");
        response={};response.present=true;response.schemaVersion=4;
        response.specialMode=rim?LightShape::CharacterResponse::SpecialMode::ScreenRim:LightShape::CharacterResponse::SpecialMode::SpecularOnly;
        if(rim) {
            for(const auto& [field,maximum]:{std::pair{"offsetScale",16.0},std::pair{"surfaceTint",1.0}}) {
                if(!value.contains(field)||!value[field].is_number())throw std::invalid_argument("Missing screen rim field");
                const double number=value[field].get<double>();
                if(!std::isfinite(number)||number<0||number>maximum)throw std::invalid_argument("Invalid screen rim field range");
            }
            response.rimOffsetScale=value["offsetScale"].get<float>();response.rimSurfaceTint=value["surfaceTint"].get<float>();
        }
        response.validate();return;
    }
    if(value.is_object()&&value.contains("schemaVersion")&&value["schemaVersion"].is_number_integer()&&value["schemaVersion"]==3) {
        if(value.size()!=6||!value.contains("composition")||value["composition"]!="color-blend"
            ||!value.contains("projectedDistance")||!value["projectedDistance"].is_boolean()
            ||!value.contains("order")||!value["order"].is_number_integer()||value["order"]<0||value["order"]>65535)
            throw std::invalid_argument("Invalid ordered color blend fields");
        for(const char* field:{"strength","facingWeight"}) {
            if(!value.contains(field)||!value[field].is_number())throw std::invalid_argument("Missing color blend weight");
            const double number=value[field].get<double>();
            if(!std::isfinite(number)||number<0||number>1)throw std::invalid_argument("Invalid color blend weight");
        }
        response={};response.present=true;response.schemaVersion=3;
        response.strength=value["strength"].get<float>();response.facingWeight=value["facingWeight"].get<float>();
        response.projectedDistance=value["projectedDistance"].get<bool>();response.order=value["order"].get<unsigned>();
        response.validate();return;
    }
    if(!value.is_object()||!value.contains("schemaVersion")
        ||!value["schemaVersion"].is_number_integer()||(value["schemaVersion"]!=1&&value["schemaVersion"]!=2)
        ||value.size()!=(value["schemaVersion"]==2?4U:3U)
        ||!value.contains("diffuseFloor")||!value["diffuseFloor"].is_number()
        ||!value.contains("compression")||!value["compression"].is_number()
        ||(value["schemaVersion"]==2&&(!value.contains("linearLength")||!value["linearLength"].is_number())))
        throw std::invalid_argument("Invalid character light response schema or fields");
    for(const char* field:{"diffuseFloor","compression"}) {
        const auto number=value.at(field).get<double>();
        if(!std::isfinite(number)||number<0||number>1)throw std::invalid_argument("Character light response values must be in [0,1]");
    }
    response={true,value["diffuseFloor"].get<float>(),value["compression"].get<float>()};
    response.schemaVersion=value["schemaVersion"].get<unsigned>();
    if(response.schemaVersion==2) {
        const auto length=value["linearLength"].get<double>();
        if(!std::isfinite(length)||length<0||length>65536)throw std::invalid_argument("Invalid character line-light length");
        response.linearLength=static_cast<float>(length);
    }
    response.validate();
}
inline void to_json(nlohmann::json& value,const LightReceivers& receivers) {
    value={{"schemaVersion",1},{"surfaces",receivers.surfaces},{"characters",receivers.characters}};
}
inline void from_json(const nlohmann::json& value,LightReceivers& receivers) {
    if(!value.is_object()||value.size()!=3||!value.contains("schemaVersion")
        ||!value["schemaVersion"].is_number_integer()||value["schemaVersion"]!=1
        ||!value.contains("surfaces")||!value["surfaces"].is_boolean()
        ||!value.contains("characters")||!value["characters"].is_boolean())
        throw std::invalid_argument("Invalid light receiver schema or flags");
    receivers={value["surfaces"].get<bool>(),value["characters"].get<bool>()};
}
inline void to_json(nlohmann::json& value,const LightInfluenceBox& box) {
    box.validate();
    value={{"enabled",box.enabled},{"worldToBox",box.worldToBox},{"falloffThreshold",box.falloffThreshold}};
}
inline void from_json(const nlohmann::json& value,LightInfluenceBox& box) {
    box.enabled=value.value("enabled",false);
    box.worldToBox=value.value("worldToBox",box.worldToBox);
    box.falloffThreshold=value.value("falloffThreshold",.8F);
    box.validate();
}
inline void to_json(nlohmann::json& value, const LightShape& shape) {
    shape.validate();
    value = {{"type", shape.type == LightKind::Directional ? "directional" : shape.type == LightKind::Spot ? "spot" : "point"},
        {"direction", shape.direction}, {"innerCone", shape.innerCone}, {"outerCone", shape.outerCone},
        {"falloff",shape.falloff==LightFalloff::InverseSquare?"inverse-square":
            shape.falloff==LightFalloff::RangePower?"range-power":
            shape.falloff==LightFalloff::SmoothInverseSquare?"smooth-inverse-square":"legacy"},
        {"falloffExponent",shape.falloffExponent},{"specularScale",shape.specularScale},
        {"influenceBox",shape.influenceBox},{"receivers",shape.receivers}};
    if(shape.characterResponse.present)value["characterResponse"]=shape.characterResponse;
}
inline void from_json(const nlohmann::json& value, LightShape& shape) {
    const auto type = value.value("type", std::string("point"));
    if (type != "point" && type != "spot" && type != "directional") throw std::invalid_argument("Unsupported light shape");
    shape.type = type == "directional" ? LightKind::Directional : type == "spot" ? LightKind::Spot : LightKind::Point;
    shape.direction = value.value("direction", shape.direction);
    shape.innerCone = value.value("innerCone", shape.innerCone);
    shape.outerCone = value.value("outerCone", shape.outerCone);
    const auto falloff=value.value("falloff",std::string("legacy"));
    if(falloff!="legacy" && falloff!="smooth-inverse-square" && falloff!="range-power" && falloff!="inverse-square")
        throw std::invalid_argument("Unsupported light falloff");
    shape.falloff=falloff=="inverse-square"?LightFalloff::InverseSquare:
        falloff=="range-power"?LightFalloff::RangePower:
        falloff=="smooth-inverse-square"?LightFalloff::SmoothInverseSquare:LightFalloff::Legacy;
    shape.falloffExponent=value.value("falloffExponent",2.F);
    shape.specularScale=value.value("specularScale",1.F);
    shape.influenceBox=value.value("influenceBox",LightInfluenceBox{});
    shape.receivers=value.value("receivers",LightReceivers{});
    shape.characterResponse=value.value("characterResponse",LightShape::CharacterResponse{});
    shape.validate();
}
}
