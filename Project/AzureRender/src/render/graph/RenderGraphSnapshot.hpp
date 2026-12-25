#pragma once

#include "render/RenderGraph.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {

// Pass and resource IDs index the declaration arrays. Positions index executionOrder.
// A missing position or lifetime indicates an inactive declaration.
struct RenderGraphSnapshot {
    using Id = std::uint32_t;
    enum class Dependency { Explicit, ReadAfterWrite, WriteAfterRead, WriteAfterWrite };
    enum class Kind { Logical, Image, Buffer };
    enum class Point { InitialRelease, BeforePass, AfterPass, FinalAcquire, RestoreImport };

    struct Pass {
        std::string name;
        std::optional<std::size_t> position;
        RenderGraphQueue requestedQueue;
        bool sideEffect = false;
        bool graphics = false;
        std::size_t chunks = 0;
        std::vector<Id> reads, writes;
        std::vector<RenderGraphUse> uses;
        std::optional<Id> groupId, subpassIndex;
    };
    struct Resource {
        std::string name;
        Kind kind;
        bool transient = false;
        bool output = false;
        std::optional<std::size_t> firstUse, lastUse, slot;
        std::optional<Id> handoff;
    };
    struct Edge {
        Id from, to;
        Dependency kind;
        std::optional<Id> resource;
        rhi::LocalReadSync sync = rhi::LocalReadSync::ExternalBarrier;
    };
    struct Barrier {
        Point point;
        std::optional<Id> pass;
        Id resource;
        std::uint32_t srcStages, dstStages, srcAccess, dstAccess;
        std::uint32_t srcFamily, dstFamily;
        std::optional<VkImageLayout> oldLayout, newLayout;
    };

    bool splitQueues = false;
    bool realized = false;
    std::vector<Id> executionOrder;
    std::vector<RenderGraphGroup> groups;
    std::vector<Pass> passes;
    std::vector<Resource> resources;
    std::vector<Edge> edges;
    std::vector<Barrier> barriers;
};

} // namespace azurerender
