#pragma once

#include "runtime/AssetDatabase.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/Level.hpp"
#include "scene/GranularSurface.hpp"

#include <stdexcept>

inline void checkSurfaceResources(const azurerender::AssetDatabase& assets) {
    using namespace azurerender;
    using Json = nlohmann::json;
    constexpr auto type = scene::GranularSurface::kTypeId;
    auto doc = Json::parse(R"({
        "schemaVersion":1, "id":"relief", "sceneType":"character",
        "resources":[{"id":"a","asset":"engine:/assets_public/test_model.gltf"},
                     {"id":"b","asset":"engine:/assets_public/test_model.gltf"}],
        "nodes":[{"id":"ground"},{"id":"walker"},{"id":"child","parentId":"walker"}]
    })");
    auto& component = doc["nodes"][0]["components"][type] = runtimeComponentRegistry().defaults(type);
    auto& data = component["data"];
    data["actor"] = "walker";
    data["heightResource"] = "a";
    const auto key = Level::parse(doc, assets).resourceKey;
    data["depth"] = .04;
    if (Level::parse(doc, assets).resourceKey != key)
        throw std::runtime_error("Scalar surface edit discarded reusable resources");
    data["heightResource"] = "b";
    if (Level::parse(doc, assets).resourceKey == key)
        throw std::runtime_error("Source changes need a new view even when two IDs share a path");
    const auto reject = [&] {
        try { (void)Level::parse(doc, assets); }
        catch (const std::invalid_argument&) { return; }
        throw std::runtime_error("Invalid surface binding reached the renderer");
    };
    data["heightResource"] = "missing";
    reject();
    data["heightResource"] = "";
    data["actor"] = "child";
    reject();
    data["actor"] = "missing";
    reject();
    data["actor"] = "";
    (void)Level::parse(doc, assets);
}
