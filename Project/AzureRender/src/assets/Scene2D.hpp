#pragma once
#include "assets/Layered2DState.hpp"
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
namespace azurerender {
class Scene2D {
public:
    static Scene2D parse(const nlohmann::json& document);
    static Scene2D load(const std::filesystem::path& path);
    nlohmann::json encode()const{return document_;}
    std::string toRml()const;
    std::shared_ptr<const Layered2DScene> layers() const { return layers_; }
    std::vector<std::string> dependencies() const;
private:
    nlohmann::json document_;
    std::shared_ptr<const Layered2DScene> layers_;
};
}
