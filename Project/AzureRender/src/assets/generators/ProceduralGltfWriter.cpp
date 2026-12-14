#include "ProceduralInternal.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
namespace azurerender::procedural {
Json GltfWriter::primitive(const std::vector<vec3>& points,const std::vector<std::uint32_t>& triangles,std::size_t materialIndex,const std::vector<std::uint16_t>& owners){
    if(triangles.empty()||triangles.size()%3||(!owners.empty()&&owners.size()!=points.size()))throw std::invalid_argument("Generated mesh has incomplete ownership or triangles");
    std::vector<float> p,n,weights;std::vector<std::uint16_t> joints;std::vector<std::uint32_t> indices;
    for(std::size_t i=0;i<triangles.size();i+=3){
        const auto a=triangles[i],b=triangles[i+1],c=triangles[i+2];
        if(a>=points.size()||b>=points.size()||c>=points.size())throw std::invalid_argument("Generated mesh index outside vertices");
        const auto face=la::cross(points[b]-points[a],points[c]-points[a]);
        if(la::length(face)<=1e-12)throw std::invalid_argument("Generated triangle is degenerate");
        const auto normal=la::normalize(face);
        for(std::size_t corner=0;corner<3;++corner){
            const auto index=triangles[i+corner];
            for(int axis=0;axis<3;++axis){p.push_back(static_cast<float>(points[index][axis]));n.push_back(static_cast<float>(normal[axis]));}
            indices.push_back(static_cast<std::uint32_t>(indices.size()));
            if(!owners.empty()){joints.insert(joints.end(),{owners[index],0,0,0});weights.insert(weights.end(),{1,0,0,0});}
        }
    }
    Json attributes={{"POSITION",accessor(p,3,"VEC3",true)},{"NORMAL",accessor(n,3,"VEC3")}};
    if(!owners.empty()){attributes["JOINTS_0"]=this->joints(joints);attributes["WEIGHTS_0"]=accessor(weights,4,"VEC4");}
    return {{"attributes",attributes},{"indices",this->indices(indices)},{"material",materialIndex},{"mode",4}};
}
std::size_t GltfWriter::material(const Json& description){
    fields(description,{"color","metallic","roughness"});const auto color=description.value("color",Json::array({.5,.7,.8,1}));
    if(!color.is_array()||color.size()!=4)throw std::invalid_argument("Material color requires four components");
    for(const auto& component:color){const auto n=finiteNumber(component);if(n<0||n>1)throw std::invalid_argument("Material color outside 0..1");}
    const auto metallic=finiteNumber(description.value("metallic",Json(0))),roughness=finiteNumber(description.value("roughness",Json(.6)));
    if(metallic<0||metallic>1||roughness<0||roughness>1)throw std::invalid_argument("Material factors outside 0..1");
    const auto index=data["materials"].size();data["materials"].push_back({{"name","procedural_material_"+std::to_string(index)},
        {"pbrMetallicRoughness",{{"baseColorFactor",color},{"metallicFactor",metallic},{"roughnessFactor",roughness}}}});return index;
}
}
