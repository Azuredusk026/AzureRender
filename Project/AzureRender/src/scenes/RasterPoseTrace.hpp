#pragma once

#include "assets/AssetDeformation.hpp"
#include "render/RenderContext.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>

namespace azurerender::internal {

// Captures the CPU pose and instance transform consumed by the raster draw.
class RasterPoseTrace {
public:
    static RasterPoseTrace& instance() {
        static RasterPoseTrace trace;
        return trace;
    }

    bool begin() {
        if (!output_.is_open() || frame_ >= limit_) return false;
        nodes_ = nlohmann::json::object();
        return true;
    }

    void record(const std::string& id, const LoadedAsset& asset, const AssetPose& pose, const Matrix4& model,
                const Vector3& minimum, const Vector3& maximum, const std::array<float, 2>& morph,
                const NodeAnimationFrame* animation) {
        const auto selection = selections_.find(id);
        if (selection == selections_.end()) return;
        const auto& request = selection->second;
        auto& row = nodes_[id];
        row = {{"model",model},{"worldBounds",{{"min",minimum},{"max",maximum}}},
               {"joints",nlohmann::json::array()},{"vertices",nlohmann::json::array()}};
        if (animation) {
            row["animation"] = {{"clip",animation->clip},{"seconds",animation->time},
                {"previousClip",animation->previousClip},{"previousSeconds",animation->previousTime},
                {"blend",animation->blend},{"expressionActive",static_cast<bool>(animation->expression)},
                {"expressionWeight",animation->expressionWeight}};
            if (!animation->clipLayers.empty()) {
                auto& layers = row["animation"]["clipLayers"] = nlohmann::json::array();
                for (const auto& frame : animation->clipLayers) {
                    const auto& layer = *frame.layer;
                    layers.push_back({{"id",layer.id},{"clip",layer.clip},{"seconds",frame.time},{"weight",frame.effectiveWeight()}});
                    if (!frame.samples.empty()) {
                        auto& record = layers.back();
                        record["state"] = frame.state;
                        for (std::size_t i = 0; i < layer.visibilitySets.size(); ++i)
                            record["selections"][layer.visibilitySets[i].parameter] = frame.selections.at(i);
                        record["blendMode"] = layer.blendMode == AnimationClipLayerBlend::Additive ? "additive" : "override";
                        const auto* dominant = &frame.samples.front();
                        for (const auto& sample : frame.samples) {
                            record["samples"].push_back({{"clip",sample.clip},{"seconds",sample.time},{"weight",sample.weight}});
                            if (sample.weight > dominant->weight) dominant = &sample;
                        }
                        record["clip"] = dominant->clip;
                    }
                }
            }
        }
        for (const auto index : request.joints) {
            if (index >= asset.nodes.size() || index >= pose.nodeWorldMatrices.size()) {
                row["joints"].push_back({{"index",index},{"unavailable",true}});
                continue;
            }
            row["joints"].push_back({{"index",index},{"name",asset.nodes[index].name},
                {"world",multiply(model,pose.nodeWorldMatrices[index])},{"localRotation",pose.local.at(index).rotation}});
        }
        for (const auto index : request.vertices) {
            if (index >= asset.vertices.size()) {
                row["vertices"].push_back({{"index",index},{"unavailable",true}});
                continue;
            }
            row["vertices"].push_back({{"index",index},
                {"world",transformPosition(model,deformedVertexPosition(asset,index,&pose,morph))}});
        }
        if (request.morphs) {
            auto& targets = row["morphs"] = nlohmann::json::object();
            for (const auto& range : asset.morphRanges) {
                auto& weights = targets[std::to_string(range.node)];
                const auto& evaluated = pose.morphWeights.at(range.node);
                for (std::size_t index=0; index<range.targets.size(); ++index)
                    weights[range.targets[index].name] = evaluated.at(index);
            }
        }
    }

    void finish() {
        if (nodes_.empty()) return;
        const auto line = nlohmann::json{{"frame",frame_},{"nodes",std::move(nodes_)}}.dump();
        constexpr std::size_t maxBytes = 192U * 1024U * 1024U;
        if (line.size()+1 > maxBytes-bytes_) {
            output_.close();
            return;
        }
        output_ << line << '\n';
        bytes_ += line.size()+1;
        ++frame_;
    }

private:
    struct Selection {
        std::vector<std::size_t> joints, vertices;
        bool morphs = false;
    };

    static std::vector<std::size_t> indices(const nlohmann::json& row, const char* key, std::size_t maximum) {
        if (!row.contains(key)) return {};
        const auto& values = row.at(key);
        if (!values.is_array() || values.size() > maximum)
            throw std::invalid_argument(std::string("Invalid raster pose selection: ") + key);
        std::vector<std::size_t> result;
        for (const auto& value : values) {
            if (!value.is_number_unsigned() && (!value.is_number_integer() || value.get<std::int64_t>() < 0))
                throw std::invalid_argument(std::string("Invalid raster pose index: ") + key);
            result.push_back(value.get<std::size_t>());
        }
        return result;
    }

    RasterPoseTrace() {
#ifdef _WIN32
        const auto* source = ::_wgetenv(L"AZURE_RENDER_POSE_TRACE");
#else
        const auto* source = std::getenv("AZURE_RENDER_POSE_TRACE");
#endif
        if (!source || !*source) return;
        const std::filesystem::path path(source);
        std::ifstream input(path);
        nlohmann::json config;
        input >> config;
        const auto& limit = config.at("frameLimit");
        if (!limit.is_number_integer()) throw std::invalid_argument("Expected an integer raster pose frame limit");
        limit_ = limit.get<std::size_t>();
        const auto& nodes = config.at("nodes");
        if (limit_ == 0 || limit_ > 10000 || !nodes.is_array() || nodes.empty() || nodes.size() > 32)
            throw std::invalid_argument("Invalid raster pose trace bounds");
        std::size_t points = 0;
        for (const auto& row : nodes) {
            const auto id = row.at("id").get<std::string>();
            auto selection = Selection{indices(row,"joints",64),indices(row,"vertices",512),row.value("morphs",false)};
            points += selection.joints.size() + selection.vertices.size();
            if (points > 512) throw std::invalid_argument("Raster pose trace point budget exceeded");
            if (id.empty() || !selections_.emplace(id,std::move(selection)).second)
                throw std::invalid_argument("Invalid or duplicate raster pose trace node");
        }
        const auto destination = path.parent_path()/"pose-frames.jsonl";
        if (std::filesystem::exists(destination))
            throw std::invalid_argument("Raster pose trace destination already exists");
        output_.open(destination);
        if (!output_) throw std::runtime_error("Cannot open raster pose trace destination");
    }

    std::map<std::string,Selection> selections_;
    std::ofstream output_;
    nlohmann::json nodes_;
    std::size_t frame_ = 0;
    std::size_t limit_ = 0;
    std::size_t bytes_ = 0;
};

}
