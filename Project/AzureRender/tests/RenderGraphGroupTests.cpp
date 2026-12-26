#include "app/RenderGraphReport.hpp"
#include "render/graph/RenderGraphSnapshot.hpp"
#include "rhi/NullRhi.hpp"

#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace azurerender;
using Usage = RenderGraphUsage;
using Sync = rhi::LocalReadSync;
using Mode = PassGroupMode;
using Id = RenderGraph::PassId;

void check(bool ok, const char* text) {
    if (!ok) throw std::runtime_error(text);
}

Id color(RenderGraph& graph, const char* name) {
    rhi::ImageBarrierDesc initial{};
    initial.image = reinterpret_cast<VkImage>(static_cast<uintptr_t>(graph.resources().size() + 1));
    return graph.importImage(name, initial);
}

void verify(Mode mode, Sync sync, const char* modeName, const char* syncName) {
    RenderGraph graph;
    const auto group = graph.addPassGroup("Resolve", mode, true);
    const auto a = color(graph, "Accumulation");
    const auto b = color(graph, "Coverage");
    const auto result = color(graph, "Result");
    std::vector<Id> recorded;
    const auto record = [&](rhi::ICommandRecorder&, const RenderGraphGroup& plan, Id index) {
        check(plan.mode == mode && plan.handoffs.size() == 1 && plan.handoffs[0].sync == sync, "Recording plan");
        recorded.push_back(plan.members.at(index));
    };
    const auto produce = graph.addGroupPass(group, "Accumulate", record);
    const auto independent = graph.addPass("Independent");
    const auto consume = graph.addGroupPass(group, "Composite", record);
    graph.dependsOn(consume, independent);
    for (auto id : {a, b}) {
        graph.attachment(produce, id, Usage::ColorAttachment, mode == Mode::SeparatePasses
            ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    graph.use(consume, b, Usage::LocalReadInput, false);
    graph.use(consume, a, Usage::LocalReadInput, false);
    graph.attachment(consume, result, Usage::ColorAttachment, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    graph.markOutput(result);
    std::string error;
    if (!graph.compile(error)) throw std::runtime_error(error);
    const auto snapshot = graph.snapshot();
    check(snapshot.executionOrder == std::vector<Id>{independent, produce, consume}, "Atomic schedule");
    check(!snapshot.passes[independent].groupId && snapshot.passes[produce].groupId == group &&
        snapshot.passes[consume].subpassIndex == 1, "Group indices");
    const auto& handoff = snapshot.groups.at(group).handoffs.at(0);
    check(handoff.from == produce && handoff.to == consume && handoff.sync == sync &&
        handoff.inputs.size() == 2 && handoff.inputs[0].location == 1 && handoff.inputs[1].inputIndex == 1 &&
        handoff.inputs[1].location == 0, "Input remapping");
    check(snapshot.resources[a].firstUse == 1 && snapshot.resources[a].lastUse == 2, "Input lifetime");
    check(snapshot.edges.size() == 3 && snapshot.edges[1].sync == sync && snapshot.edges[2].sync == sync,
        "Synchronization reason");
    const bool separate = mode == Mode::SeparatePasses;
    check(snapshot.barriers.size() == (separate ? 2u : 0u), "Redundant/missing external barrier");
    for (const auto& barrier : snapshot.barriers) {
        check(barrier.pass == consume && barrier.oldLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL &&
            barrier.newLayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
            barrier.srcAccess == VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT &&
            barrier.dstAccess == VK_ACCESS_SHADER_READ_BIT, "Sampled transition");
    }
    const auto& dep = handoff.dependency;
    if (!separate) {
        check(dep.srcSubpass == 0 && dep.dstSubpass == 1 && dep.dependencyFlags == VK_DEPENDENCY_BY_REGION_BIT &&
            (dep.dstAccessMask & VK_ACCESS_INPUT_ATTACHMENT_READ_BIT) != 0 &&
            (dep.srcAccessMask & VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT) != 0, "Region dependency");
    }
    rhi::NullCommandRecorder recorder;
    graph.execute(&recorder);
    check(recorded == std::vector<Id>{produce, consume} && recorder.imageBarrierBatches == (separate ? 1u : 0u),
        "One command per member");
    const auto file = std::filesystem::temp_directory_path() /
        (std::string("azure-graph-") + modeName + "-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    writeRenderGraphReport(file, snapshot, 123);
    const auto data = nlohmann::json::parse(std::ifstream(file));
    std::filesystem::remove(file);
    check(data["schemaVersion"] == 2 && data["submission"] == 123 && data["groups"][0]["mode"] == modeName &&
          data["groups"][0]["handoffs"][0]["inputs"][0]["resource"] == b &&
          data["passes"][consume]["subpassIndex"] == 1 && data["passes"][independent]["groupId"].is_null() &&
          data["edges"][1]["sync"] == syncName && data["edges"][1]["kind"] == "readAfterWrite" &&
          data["resources"][b]["firstUse"] == 1 && data["resources"][b]["slot"].is_null(), "JSON v2 fields");
}

void transientColors(Mode mode) {
    const bool dynamic = mode == Mode::DynamicLocalReadGroup;
    const auto inputLayout = dynamic ? VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR
                                     : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkImageCreateInfo colorOnly{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    colorOnly.imageType = VK_IMAGE_TYPE_2D;
    colorOnly.format = VK_FORMAT_R8G8B8A8_UNORM;
    colorOnly.extent = {64, 64, 1};
    colorOnly.mipLevels = colorOnly.arrayLayers = 1;
    colorOnly.samples = VK_SAMPLE_COUNT_1_BIT;
    colorOnly.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    auto input = colorOnly;
    input.usage |= VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;

    const auto verify = [&](const VkImageCreateInfo& source, const VkImageCreateInfo& output,
                            const char* invalidResource, bool firstMember = false) {
        RenderGraph graph;
        const auto noop = [](auto&, const auto&, auto) {};
        const auto group = graph.addPassGroup("Combine", mode, true);
        const auto produce = graph.addGroupPass(group, "Produce", noop);
        const auto consume = graph.addGroupPass(group, "Consume", noop);
        const auto a = graph.createTransientImage("Source", source);
        const auto b = graph.createTransientImage("Output", output);
        graph.attachment(produce, a, Usage::ColorAttachment, inputLayout);
        graph.use(consume, a, Usage::LocalReadInput, false);
        graph.attachment(firstMember ? produce : consume, b, Usage::ColorAttachment,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        const auto reuse = graph.addPass("Overwrite");
        graph.use(reuse, a, Usage::ColorAttachment, true);
        std::string error;
        const bool compiled = graph.compile(error);
        if (invalidResource) {
            check(!compiled && error.find(invalidResource) != std::string::npos &&
                  graph.executionOrder().empty() && graph.barriers().empty(), "Incompatible fused attachment");
            return;
        }
        if (!compiled) throw std::runtime_error(error);
        const auto snapshot = graph.snapshot();
        check(snapshot.barriers.size() == 1 && snapshot.barriers[0].pass == reuse &&
              snapshot.barriers[0].resource == a && snapshot.barriers[0].oldLayout == inputLayout &&
              snapshot.barriers[0].newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL &&
              (snapshot.barriers[0].srcAccess & VK_ACCESS_INPUT_ATTACHMENT_READ_BIT),
              "Reusing a local input must honor its scope exit layout and last read");
    };
    verify(input, colorOnly, nullptr);
    verify(colorOnly, colorOnly, "Source");
    auto invalid = colorOnly;
    invalid.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    verify(input, invalid, "Output");
    verify(input, invalid, "Output", true);
    invalid = colorOnly;
    invalid.samples = VK_SAMPLE_COUNT_4_BIT;
    verify(input, invalid, "Output");
    invalid = colorOnly;
    invalid.mipLevels = 2;
    verify(input, invalid, "Output");
    invalid = colorOnly;
    invalid.arrayLayers = 2;
    verify(input, invalid, "Output");
}

void invalid() {
    const auto noop = [](auto&, const auto&, auto) {};
    for (unsigned issue = 0; issue < 9; ++issue) {
        RenderGraph graph;
        const auto group = graph.addPassGroup("Filter", Mode::DynamicLocalReadGroup, issue != 0);
        const auto a = graph.addGroupPass(group, "Source", noop);
        const auto middle = graph.addPass("Interposed");
        const auto b = graph.addGroupPass(group, "Destination", noop);
        const auto image = color(graph, "Color");
        const auto other = color(graph, "Other");
        graph.use(a, image, Usage::ColorAttachment, true);
        graph.use(b, issue == 1 ? other : image, Usage::LocalReadInput, issue == 2);
        if (issue == 3) graph.dependsOn(a, b);
        if (issue == 4) {
            graph.dependsOn(middle, a);
            graph.dependsOn(b, middle);
        }
        if (issue == 5) graph.use(b, other, Usage::Sampled, false);
        if (issue == 6) graph.use(middle, other, Usage::LocalReadInput, false);
        if (issue == 7) {
            graph.use(a, other, Usage::Storage, true);
            graph.read(b, other);
        }
        if (issue == 8) {
            const auto another = graph.addPassGroup("Second", Mode::SubpassGroup);
            const auto c = graph.addGroupPass(another, "Third", noop);
            const auto d = graph.addGroupPass(another, "Fourth", noop);
            graph.use(c, other, Usage::ColorAttachment, true);
            graph.use(d, other, Usage::LocalReadInput, false);
            graph.dependsOn(c, a);
            graph.dependsOn(b, d);
        }
        std::string error;
        check(!graph.compile(error) && !error.empty() && graph.executionOrder().empty() &&
              graph.barriers().empty(), "Invalid group exposed a partial plan");
    }
}
} // namespace

int main() try {
    verify(Mode::SeparatePasses, Sync::ExternalBarrier, "separatePasses", "externalBarrier");
    verify(Mode::SubpassGroup, Sync::SubpassDependency, "subpassGroup", "subpassDependency");
    verify(Mode::DynamicLocalReadGroup, Sync::LocalReadByRegion, "dynamicLocalReadGroup", "localReadByRegion");
    transientColors(Mode::SubpassGroup);
    transientColors(Mode::DynamicLocalReadGroup);
    invalid();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
