#pragma once

#include "render/LightBuffer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender {

struct ClusterGridDesc {
    std::uint32_t x = 1;
    std::uint32_t y = 1;
    std::uint32_t z = 1;
    float nearPlane = 0.1F;
    float farPlane = 100.0F;
    float projectionScaleX = 1.0F;
    float projectionScaleY = 1.0F;
    bool orthographic = false;
    float projectionOffsetX=0,projectionOffsetY=0;
    bool operator==(const ClusterGridDesc& o) const {
        return x==o.x&&y==o.y&&z==o.z&&nearPlane==o.nearPlane&&farPlane==o.farPlane
            &&projectionScaleX==o.projectionScaleX&&projectionScaleY==o.projectionScaleY
            &&orthographic==o.orthographic&&projectionOffsetX==o.projectionOffsetX&&projectionOffsetY==o.projectionOffsetY;
    }
    bool operator!=(const ClusterGridDesc& o) const {return !(*this==o);}
};

class ClusteredLightGrid final {
public:
    static constexpr std::uint32_t kReceiverRangeLayoutVersion=2;
    static constexpr std::uint32_t kReceiverRangeCount=4;
    enum class ReceiverRange : std::uint32_t { Surface=0,Character=1,SurfaceEmission=2,CharacterBlend=3 };
    struct ReceiverData {
        using Header = std::array<std::uint32_t, 2>; // offset and count in indices
        std::vector<Header> headers;
        std::vector<std::uint32_t> indices;
    };
    explicit ClusteredLightGrid(ClusterGridDesc desc) { configure(desc); }

    // Starts a new assignment while retaining storage for an equal cell count.
    // References to prior memberships are invalidated by configure()/assign().
    // Invalid configuration or allocation failure preserves the previous grid.
    void configure(ClusterGridDesc desc) {
        if (desc.x == 0 || desc.y == 0 || desc.z == 0
            || !(desc.nearPlane > 0.0F) || !(desc.farPlane > desc.nearPlane)) {
            throw std::invalid_argument("Invalid clustered light grid");
        }
        for(float offset:{desc.projectionOffsetX,desc.projectionOffsetY})if(!std::isfinite(offset)||std::abs(offset)>2)
            throw std::invalid_argument("Invalid clustered projection offset");
        // The shader addresses four consecutive headers with a 32-bit index.
        const auto plane = std::uint64_t(desc.x) * desc.y;
        if (plane > UINT32_MAX / kReceiverRangeCount / desc.z)
            throw std::length_error("Cluster receiver headers exceed the GPU range");
        const auto count = static_cast<std::size_t>(plane * desc.z);
        if(count!=clusters_.size()){
            std::vector<std::vector<std::uint32_t>> replacement(count);
            clusters_.swap(replacement);
        }else for(auto& cluster:clusters_)cluster.clear();
        desc_=desc;
        clipBounds_.reset();
        assignmentCached_=false;receiverPacked_=false;
    }

    // Only membership inputs participate: colour/intensity updates keep the list.
    void assign(const std::vector<RenderLight>& lights) {
        if (lights.size() > UINT32_MAX) throw std::length_error("Too many lights for cluster indices");
        nextKeys_.clear();nextKeys_.reserve(lights.size());
        for(const auto& light:lights)nextKeys_.push_back(assignmentKey(light));
        if(assignmentCached_ && nextKeys_==priorKeys_)return;
        assignmentCached_=false;receiverPacked_=false;
        for (auto& cluster : clusters_) cluster.clear();
        for (std::size_t index = 0; index < lights.size(); ++index) {
            const RenderLight& light = lights[index];
            if(light.shape.type==LightKind::Directional||light.shape.characterResponse.isProjectedColorBlend()) {
                for(auto& cluster:clusters_)cluster.push_back(static_cast<std::uint32_t>(index));
                continue;
            }
            const float radius = std::max(light.radius, 0.0F);
            const float centerDepth = light.clusterPosition[2];
            const float minimumDepth = std::max(
                desc_.nearPlane, centerDepth - radius);
            const float maximumDepth = std::min(
                desc_.farPlane, centerDepth + radius);
            if (!(radius > 0.0F) || maximumDepth < minimumDepth
                || centerDepth + radius < desc_.nearPlane
                || centerDepth - radius > desc_.farPlane) {
                continue;
            }
            const auto axis = [](const float value, const std::uint32_t count) {
                return std::min<std::uint32_t>(
                    count - 1,
                    static_cast<std::uint32_t>(std::clamp((value + 1.0F) * 0.5F
                        * static_cast<float>(count), 0.0F,
                        static_cast<float>(count - 1))));
            };
            const float projectedRadius = desc_.orthographic
                ? radius : radius / minimumDepth;
            float minimumX = light.clusterPosition[0]
                - std::abs(desc_.projectionScaleX) * projectedRadius;
            float maximumX = light.clusterPosition[0]
                + std::abs(desc_.projectionScaleX) * projectedRadius;
            float minimumY = light.clusterPosition[1]
                - std::abs(desc_.projectionScaleY) * projectedRadius;
            float maximumY = light.clusterPosition[1]
                + std::abs(desc_.projectionScaleY) * projectedRadius;
            if (light.viewSpaceBounds) {
                const auto interval = [&](unsigned axis, float projectionScale) {
                    const float offset=axis==0?desc_.projectionOffsetX:desc_.projectionOffsetY;
                    const float low = light.viewPosition[axis] - radius;
                    const float high = light.viewPosition[axis] + radius;
                    if (desc_.orthographic) return std::array<float,2>{std::min(low*projectionScale,high*projectionScale)+offset,
                        std::max(low*projectionScale,high*projectionScale)+offset};
                    // Project the clipped view-space AABB, not a sphere center
                    // behind the camera. This is conservative at the near plane.
                    const std::array<float,4> corners{low/minimumDepth*projectionScale,low/maximumDepth*projectionScale,
                        high/minimumDepth*projectionScale,high/maximumDepth*projectionScale};
                    return std::array<float,2>{*std::min_element(corners.begin(),corners.end())+offset,
                        *std::max_element(corners.begin(),corners.end())+offset};
                };
                const auto x = interval(0, desc_.projectionScaleX);
                const auto y = interval(1, desc_.projectionScaleY);
                minimumX=x[0];maximumX=x[1];minimumY=y[0];maximumY=y[1];
            }
            if (maximumX < -1.0F || minimumX > 1.0F
                || maximumY < -1.0F || minimumY > 1.0F) {
                continue;
            }
            const std::uint32_t firstX = axis(minimumX, desc_.x);
            const std::uint32_t lastX = axis(maximumX, desc_.x);
            const std::uint32_t firstY = axis(minimumY, desc_.y);
            const std::uint32_t lastY = axis(maximumY, desc_.y);
            const auto depthSlice = [this](const float depth) {
                const float logarithmic = std::log(
                    std::max(depth, desc_.nearPlane) / desc_.nearPlane)
                    / std::log(desc_.farPlane / desc_.nearPlane);
                return std::min<std::uint32_t>(
                    desc_.z - 1,
                    static_cast<std::uint32_t>(std::clamp(
                        logarithmic, 0.0F, 0.999999F)
                        * static_cast<float>(desc_.z)));
            };
            const std::uint32_t firstZ = depthSlice(minimumDepth);
            const std::uint32_t lastZ = depthSlice(maximumDepth);
            const bool clipBox=light.clusterBox.has_value() && light.shape.influenceBox.enabled
                && light.shape.receivers.surfaces && !light.shape.receivers.characters
                && std::isfinite(desc_.projectionScaleX) && std::abs(desc_.projectionScaleX)>1e-12F
                && std::isfinite(desc_.projectionScaleY) && std::abs(desc_.projectionScaleY)>1e-12F;
            const auto* bounds = clipBox ? &clipBounds() : nullptr;
            for (std::uint32_t z = firstZ; z <= lastZ; ++z) {
                for (std::uint32_t y = firstY; y <= lastY; ++y) {
                    for (std::uint32_t x = firstX; x <= lastX; ++x) {
                        if (bounds && !clusterIntersectsInfluenceBox(*light.clusterBox,
                            bounds->x[x], bounds->y[y], bounds->depth[z], desc_.orthographic)) continue;
                        clusters_[linearIndex(x, y, z)].push_back(
                            static_cast<std::uint32_t>(index));
                    }
                }
            }
        }
        priorKeys_.swap(nextKeys_);assignmentCached_=true;
    }

    [[nodiscard]] std::size_t clusterCount() const noexcept {
        return static_cast<std::size_t>(desc_.x) * desc_.y * desc_.z;
    }
    [[nodiscard]] const std::vector<std::uint32_t>& indicesFor(
        std::uint32_t x, std::uint32_t y, std::uint32_t z) const {
        if (x >= desc_.x || y >= desc_.y || z >= desc_.z) throw std::out_of_range("Cluster index");
        return clusters_[linearIndex(x, y, z)];
    }
    [[nodiscard]] std::vector<std::uint32_t> gpuIndexData() const {
        std::vector<std::uint32_t> result;
        gpuIndexData(result);
        return result;
    }
    [[nodiscard]] std::size_t referenceCount() const noexcept {
        std::size_t count = 0;
        for (const auto& cluster : clusters_) count += cluster.size();
        return count;
    }
    void gpuIndexData(std::vector<std::uint32_t>& result) const {
        result.reserve(referenceCount());
        result.clear();
        for (const auto& cluster : clusters_) result.insert(result.end(), cluster.begin(), cluster.end());
    }
    [[nodiscard]] std::vector<std::array<std::uint32_t, 2>> gpuHeaderData() const {
        std::vector<std::array<std::uint32_t, 2>> result;
        gpuHeaderData(result);
        return result;
    }
    void gpuHeaderData(std::vector<std::array<std::uint32_t, 2>>& result) const {
        result.reserve(clusters_.size());
        result.clear();
        std::uint32_t offset = 0;
        for (const auto& cluster : clusters_) {
            result.push_back({offset, static_cast<std::uint32_t>(cluster.size())});
            offset += static_cast<std::uint32_t>(cluster.size());
        }
    }
    // Ranges can share storage. Consume [offset, offset + count) in original light order.
    // The grid owns the view until the next assignment or reconfiguration.
    [[nodiscard]] const ReceiverData& gpuReceiverData() const {
        if (!receiverPacked_) {
            packReceivers();
            receiverPacked_ = true;
        }
        return receivers_;
    }
    void gpuReceiverData(std::vector<ReceiverData::Header>& headers, std::vector<std::uint32_t>& indices) const {
        const auto& data = gpuReceiverData();
        headers = data.headers;
        indices = data.indices;
    }
    [[nodiscard]] const ClusterGridDesc& desc() const noexcept { return desc_; }

private:
    using Interval = std::array<double, 2>;
    struct ClipBounds {
        std::vector<Interval> x, y, depth;
    };
    const ClipBounds& clipBounds() {
        if (!clipBounds_) {
            // The outward-padded frustum intervals depend only on the grid projection.
            const auto axisBounds = [](unsigned count, double scale, double offset) {
                std::vector<Interval> ranges(count);
                for (unsigned i = 0; i < count; ++i) {
                    const double low = ((2.0*i/count-1)-offset-1e-5)/scale;
                    const double high = ((2.0*(i+1)/count-1)-offset+1e-5)/scale;
                    ranges[i] = {std::min(low, high), std::max(low, high)};
                }
                return ranges;
            };
            ClipBounds bounds{axisBounds(desc_.x, desc_.projectionScaleX, desc_.projectionOffsetX),
                              axisBounds(desc_.y, desc_.projectionScaleY, desc_.projectionOffsetY),
                              std::vector<Interval>(desc_.z)};
            const double depthRatio = double(desc_.farPlane)/desc_.nearPlane;
            const auto slice = [&](unsigned edge) {
                return desc_.nearPlane*std::pow(depthRatio, double(edge)/desc_.z);
            };
            double previous = slice(0);
            for (unsigned z = 0; z < desc_.z; ++z) {
                const double next = slice(z+1);
                bounds.depth[z] = {previous*(1-1e-4), next*(1+1e-4)};
                previous = next;
            }
            clipBounds_ = std::move(bounds);
        }
        return *clipBounds_;
    }

    struct AssignmentKey {
        std::array<float,3> clusterPosition{},viewPosition{};
        float radius=0;
        LightKind type{};
        bool viewSpace = false, projectedBlend = false, boxEnabled = false;
        std::array<bool, kReceiverRangeCount> receivers{};
        std::optional<ClusterLightInfluenceBox> box;
        bool operator==(const AssignmentKey& o) const {
            return clusterPosition==o.clusterPosition&&viewPosition==o.viewPosition&&radius==o.radius&&type==o.type
                && viewSpace == o.viewSpace && projectedBlend == o.projectedBlend
                && boxEnabled == o.boxEnabled && receivers == o.receivers && box == o.box;
        }
    };
    static AssignmentKey assignmentKey(const RenderLight& light) {
        const auto& shape = light.shape;
        const bool surface = shape.receivers.surfaces, character = shape.receivers.characters;
        const bool blend = shape.characterResponse.isColorBlend();
        return {{light.clusterPosition[0], light.clusterPosition[1], light.clusterPosition[2]},
                light.viewPosition, light.radius, shape.type, light.viewSpaceBounds,
                shape.characterResponse.isProjectedColorBlend(), shape.influenceBox.enabled,
                {surface, character, blend ? character : surface, blend && character}, light.clusterBox};
    }

    // Two categories have identical ordered ranges in every cell if every light
    // makes the same inclusion decision. Compute the four choices once per assignment.
    [[nodiscard]] auto receiverSources() const {
        std::array<std::size_t, kReceiverRangeCount> sources{};
        for (std::size_t category = 0; category < sources.size(); ++category) {
            auto& source = sources[category];
            for (; source < category; ++source) {
                if (std::all_of(priorKeys_.begin(), priorKeys_.end(), [&](const auto& key) {
                        return key.receivers[category] == key.receivers[source];
                    })) break;
            }
        }
        return sources;
    }

    void packReceivers() const {
        const auto sources = receiverSources();
        auto& headers = receivers_.headers;
        auto& indices = receivers_.indices;
        headers.resize(clusters_.size() * kReceiverRangeCount);
        indices.clear();
        for (std::size_t cell = 0; cell < clusters_.size(); ++cell) {
            const auto& cluster = clusters_[cell];
            auto* row = headers.data() + cell * kReceiverRangeCount;
            if (cell && cluster == clusters_[cell - 1]) {
                std::copy_n(row - kReceiverRangeCount, kReceiverRangeCount, row);
                continue;
            }
            for (std::size_t category = 0; category < sources.size(); ++category) {
                if (sources[category] != category) {
                    row[category] = row[sources[category]];
                    continue;
                }
                if (cluster.size() > UINT32_MAX - indices.size())
                    throw std::length_error("Cluster receiver indices exceed the GPU range");
                const auto offset = static_cast<std::uint32_t>(indices.size());
                for (const auto index : cluster)
                    if (priorKeys_.at(index).receivers[category]) indices.push_back(index);
                row[category] = {offset, static_cast<std::uint32_t>(indices.size() - offset)};
            }
        }
    }
    std::vector<AssignmentKey> priorKeys_,nextKeys_;
    bool assignmentCached_=false;
    mutable bool receiverPacked_=false;
    mutable ReceiverData receivers_;
    [[nodiscard]] std::size_t linearIndex(std::uint32_t x, std::uint32_t y, std::uint32_t z) const noexcept {
        return (static_cast<std::size_t>(z) * desc_.y + y) * desc_.x + x;
    }
    ClusterGridDesc desc_;
    std::optional<ClipBounds> clipBounds_;
    std::vector<std::vector<std::uint32_t>> clusters_;
};

}  // namespace azurerender
