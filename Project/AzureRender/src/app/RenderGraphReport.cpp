#include "app/RenderGraphReport.hpp"

#include "foundation/NativeFilePath.hpp"
#include "render/graph/RenderGraphSnapshot.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <optional>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;
using Graph = RenderGraphSnapshot;

template<class T>
Json nullable(const std::optional<T>& value) {
    return value ? Json(*value) : Json(nullptr);
}

const char* name(RenderGraphUsage usage) {
    using Usage = RenderGraphUsage;
    switch (usage) {
    case Usage::Sampled: return "sampled";
    case Usage::VertexSampled: return "vertexSampled";
    case Usage::ComputeSampled: return "computeSampled";
    case Usage::ColorAttachment: return "colorAttachment";
    case Usage::DepthAttachment: return "depthAttachment";
    case Usage::Storage: return "storage";
    case Usage::VertexStorage: return "vertexStorage";
    case Usage::FragmentStorage: return "fragmentStorage";
    case Usage::GraphicsStorage: return "graphicsStorage";
    case Usage::TransferSrc: return "transferSrc";
    case Usage::TransferDst: return "transferDst";
    case Usage::Present: return "present";
    case Usage::VertexBuffer: return "vertexBuffer";
    case Usage::IndexBuffer: return "indexBuffer";
    case Usage::IndirectBuffer: return "indirectBuffer";
    case Usage::DepthReadAttachment: return "depthReadAttachment";
    case Usage::FragmentUniform: return "fragmentUniform";
    case Usage::LocalReadInput: return "localReadInput";
    }
    throw std::logic_error("Unknown graph usage");
}

const char* name(PassGroupMode mode) {
    switch (mode) {
    case PassGroupMode::SeparatePasses: return "separatePasses";
    case PassGroupMode::SubpassGroup: return "subpassGroup";
    case PassGroupMode::DynamicLocalReadGroup: return "dynamicLocalReadGroup";
    }
    throw std::logic_error("Unknown graph group");
}

const char* name(rhi::LocalReadSync sync) {
    switch (sync) {
    case rhi::LocalReadSync::ExternalBarrier: return "externalBarrier";
    case rhi::LocalReadSync::SubpassDependency: return "subpassDependency";
    case rhi::LocalReadSync::LocalReadByRegion: return "localReadByRegion";
    }
    throw std::logic_error("Unknown graph synchronization");
}

const char* name(Graph::Dependency kind) {
    switch (kind) {
    case Graph::Dependency::Explicit: return "explicit";
    case Graph::Dependency::ReadAfterWrite: return "readAfterWrite";
    case Graph::Dependency::WriteAfterRead: return "writeAfterRead";
    case Graph::Dependency::WriteAfterWrite: return "writeAfterWrite";
    }
    throw std::logic_error("Unknown graph dependency");
}

const char* name(Graph::Kind kind) {
    switch (kind) {
    case Graph::Kind::Logical: return "logical";
    case Graph::Kind::Image: return "image";
    case Graph::Kind::Buffer: return "buffer";
    }
    throw std::logic_error("Unknown graph resource");
}

const char* name(Graph::Point point) {
    switch (point) {
    case Graph::Point::InitialRelease: return "initialRelease";
    case Graph::Point::BeforePass: return "beforePass";
    case Graph::Point::AfterPass: return "afterPass";
    case Graph::Point::FinalAcquire: return "finalAcquire";
    case Graph::Point::RestoreImport: return "restoreImport";
    }
    throw std::logic_error("Unknown graph barrier");
}

Json describePass(std::size_t id, const Graph::Pass& pass, bool splitQueues) {
    const auto* queue = pass.requestedQueue == RenderGraphQueue::AsyncCompute ? "asyncCompute" : "graphics";
    auto uses = Json::array();
    for (const auto& use : pass.uses) {
        uses.push_back({{"resource", use.resource}, {"usage", name(use.usage)}, {"write", use.write},
                        {"attachmentFinalLayout", use.attachmentFinalLayout},
                        {"transitionBeforeLoad", use.transitionBeforeLoad}});
    }
    return {{"id", id}, {"name", pass.name}, {"position", nullable(pass.position)},
            {"requestedQueue", queue}, {"queue", pass.position ? Json(splitQueues ? queue : "graphics") : Json(nullptr)},
            {"sideEffect", pass.sideEffect}, {"graphics", pass.graphics}, {"chunks", pass.chunks},
            {"groupId", nullable(pass.groupId)}, {"subpassIndex", nullable(pass.subpassIndex)},
            {"reads", pass.reads}, {"writes", pass.writes}, {"uses", std::move(uses)}};
}

Json describe(const Graph& graph, std::uint64_t submission) {
    Json report{{"schemaVersion", 2}, {"submission", submission}, {"splitQueues", graph.splitQueues},
                {"realized", graph.realized}, {"executionOrder", graph.executionOrder},
                {"groups", Json::array()},
                {"passes", Json::array()}, {"resources", Json::array()}, {"edges", Json::array()},
                {"barriers", Json::array()}};
    auto& passes = report.at("passes");
    for (const auto& pass : graph.passes)
        passes.push_back(describePass(passes.size(), pass, graph.splitQueues));
    for (const auto& group : graph.groups) {
        auto handoffs = Json::array();
        for (const auto& h : group.handoffs) {
            auto inputs = Json::array();
            for (const auto& input : h.inputs)
                inputs.push_back({{"resource", input.resource}, {"location", input.location},
                                  {"inputIndex", input.inputIndex}});
            const auto& d = h.dependency;
            handoffs.push_back({{"from", h.from}, {"to", h.to}, {"sync", name(h.sync)},
                {"srcStages", d.srcStageMask}, {"dstStages", d.dstStageMask},
                {"srcAccess", d.srcAccessMask}, {"dstAccess", d.dstAccessMask},
                {"dependencyFlags", d.dependencyFlags}, {"inputs", std::move(inputs)}});
        }
        report.at("groups").push_back({{"id", group.id}, {"name", group.name}, {"mode", name(group.mode)},
            {"members", group.members}, {"handoffs", std::move(handoffs)}});
    }

    auto& resources = report.at("resources");
    for (const auto& r : graph.resources) {
        resources.push_back({{"id", resources.size()}, {"name", r.name}, {"kind", name(r.kind)},
                             {"transient", r.transient}, {"output", r.output}, {"firstUse", nullable(r.firstUse)},
                             {"lastUse", nullable(r.lastUse)}, {"slot", nullable(r.slot)},
                             {"handoffPass", nullable(r.handoff)}});
    }
    for (const auto& edge : graph.edges) {
        report.at("edges").push_back({{"from", edge.from}, {"to", edge.to}, {"kind", name(edge.kind)},
                                      {"resource", nullable(edge.resource)}, {"sync", name(edge.sync)}});
    }
    for (const auto& b : graph.barriers) {
        report.at("barriers").push_back({
            {"point", name(b.point)}, {"pass", nullable(b.pass)}, {"resource", b.resource},
            {"srcStages", b.srcStages}, {"dstStages", b.dstStages}, {"srcAccess", b.srcAccess},
            {"dstAccess", b.dstAccess}, {"srcFamily", b.srcFamily}, {"dstFamily", b.dstFamily},
            {"oldLayout", nullable(b.oldLayout)}, {"newLayout", nullable(b.newLayout)}});
    }
    return report;
}
} // namespace

void writeRenderGraphReport(const std::filesystem::path& destination, const RenderGraphSnapshot& graph,
                            std::uint64_t submission) {
    const auto text = describe(graph, submission).dump(2) + '\n';
    const auto path = nativeFilePath(destination);
#ifdef _WIN32
    auto* file = _wfopen(path.c_str(), L"wbx");
#else
    auto* file = std::fopen(path.c_str(), "wbx");
#endif
    if (!file) throw std::runtime_error("Cannot create a new graph report at " + destination.u8string());
    const auto written = std::fwrite(text.data(), 1, text.size(), file);
    if (std::fclose(file) != 0 || written != text.size())
        throw std::runtime_error("Incomplete graph report at " + destination.u8string());
}

} // namespace azurerender
