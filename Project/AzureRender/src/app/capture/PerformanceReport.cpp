#include "app/capture/PerformanceReport.hpp"

#include "app/DeviceSwapchainHost.hpp"
#include "app/FramePacingHistory.hpp"
#include "app/FrameStatistics.hpp"
#include "app/GpuTimingHistory.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "rhi/PipelineInspection.hpp"
#include "runtime/ResourceFrameTrace.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace azurerender::capture {
namespace {
void appendCpu(std::ostream& output, const FrameStatistics& cpu) {
    output
        << "  \"cpuFrame\": {\n"
        << "    \"attempts\": " << cpu.frameAttempts << ",\n"
        << "    \"completedFrames\": " << cpu.completedCpuFrames << ",\n"
        << "    \"sampleOffsetFrame\": " << cpu.completedCpuFrames-cpu.workSamplesMs.size() << ",\n"
        << "    \"frameSlotWaitMilliseconds\": " << cpu.frameSlotWaitMilliseconds << ",\n"
        << "    \"acquireMilliseconds\": " << cpu.acquireMilliseconds << ",\n"
        << "    \"submitMilliseconds\": " << cpu.submitMilliseconds << ",\n"
        << "    \"presentMilliseconds\": " << cpu.presentMilliseconds << ",\n"
        << "    \"cpuFrameMilliseconds\": " << cpu.cpuFrameMilliseconds << ",\n"
        << "    \"workSamplesMs\": " << nlohmann::json(cpu.workSamplesMs).dump() << ",\n"
        << R"(    "workStageColumns": ["levelPoll","levelSnapshot","sceneFrame","rendererUpdate","recordCommands","other"],)" << "\n"
        << "    \"workStagesMs\": " << nlohmann::json(cpu.workStagesMs).dump() << ",\n"
        << "    \"frameNumbers\": " << nlohmann::json(cpu.frameNumbers).dump() << ",\n"
        << R"(    "workDetails": {"levelPoll":{"columns":["preload","runtimeCommit","rendererCommit","fallbackLoad","other"],"samplesMs":)"
        << nlohmann::json(cpu.levelPollTimesMs).dump()
        << R"(},"sceneFrame":{"columns":["input","advance","presentation","renderScene","description","cameraPose","other"],"samplesMs":)"
        << nlohmann::json(cpu.sceneFrameTimesMs).dump()
        << R"(},"other":{"columns":)" << nlohmann::json(CpuFrameIntervals::hostColumns).dump()
        << R"(,"samplesMs":)" << nlohmann::json(cpu.hostTimesMs).dump() << "}},\n"
        << "    \"totalSamplesMs\": " << nlohmann::json(cpu.totalSamplesMs).dump() << ",\n"
        << "    \"waitSamplesMs\": " << nlohmann::json(cpu.waitSamplesMs).dump() << ",\n"
        << "    \"physicsSamplesMs\": " << nlohmann::json(cpu.physicsSamplesMs).dump() << ",\n"
        << "    \"physicsStepCounts\": " << nlohmann::json(cpu.physicsStepCounts).dump() << "\n"
        << "  },\n";
}

void appendSubmissions(std::ostream& output, const FrameStatistics& cpu) {
    output
        << "  \"submission\": {\n"
        << "    \"frames\": " << cpu.frames << ",\n"
        << "    \"instances\": " << cpu.instances << ",\n"
        << "    \"indirectDrawCalls\": " << cpu.indirectDrawCalls << ",\n"
        << "    \"visibleInstances\": " << cpu.visibleInstances << ",\n"
        << "    \"visibleRatio\": " << (cpu.instances > 0
            ? static_cast<double>(cpu.visibleInstances) / cpu.instances : 0.0) << ",\n"
        << "    \"recordingMilliseconds\": " << cpu.recordingMilliseconds << ",\n"
        << "    \"graphPreparationMilliseconds\": " << cpu.graphPreparationMilliseconds << ",\n"
        << "    \"workerWaitMilliseconds\": " << cpu.workerWaitMilliseconds << ",\n"
        << "    \"graphExecutionMilliseconds\": " << cpu.graphExecutionMilliseconds << ",\n"
        << "    \"workerRecordedPasses\": " << cpu.workerRecordedPasses << ",\n"
        << "    \"workerRecordedChunks\": " << cpu.workerRecordedChunks << ",\n"
        << "    \"drawCalls\": " << cpu.drawCalls << ",\n"
        << "    \"descriptorSetBinds\": "
        << cpu.descriptorSetBinds << ",\n"
        << "    \"pipelineBinds\": "
        << cpu.pipelineBinds << ",\n"
        << "    \"pushConstantUpdates\": "
        << cpu.pushConstantUpdates << ",\n"
        << "    \"drawCallsPerFrame\": "
        << (cpu.frames > 0
                ? static_cast<double>(cpu.drawCalls)
                    / static_cast<double>(cpu.frames)
                : 0.0) << ",\n"
        << "    \"descriptorSetBindsPerFrame\": "
        << (cpu.frames > 0
                ? static_cast<double>(cpu.descriptorSetBinds)
                    / static_cast<double>(cpu.frames)
                : 0.0) << "\n"
        << "  },\n";
}

void appendMemory(std::ostream& output, const DeviceSwapchainHost& device) {
    const auto& memory = device.allocator().statistics();
    output
        << "  \"allocator\": {\n"
        << "    \"bufferAllocations\": "
        << memory.bufferAllocations << ",\n"
        << "    \"imageAllocations\": "
        << memory.imageAllocations << ",\n"
        << "    \"liveBuffers\": "
        << memory.liveBuffers << ",\n"
        << "    \"liveImages\": "
        << memory.liveImages << ",\n"
        << "    \"bufferBytes\": "
        << memory.bufferBytes << ",\n"
        << "    \"imageBytes\": "
        << memory.imageBytes << ",\n"
        << "    \"liveBufferBytes\": " << memory.liveBufferBytes << ",\n"
        << "    \"liveImageBytes\": " << memory.liveImageBytes << ",\n"
        << "    \"deviceLocalPeakBytes\": " << memory.deviceLocalPeakBytes << ",\n"
        << "    \"bufferMemoryProperties\": {\n"
        << "      \"samples\": " << memory.bufferMemoryPropertySamples << ",\n"
        << "      \"liveDeviceLocalBytes\": " << memory.liveDeviceLocalBufferBytes << ",\n"
        << "      \"liveNonDeviceLocalBytes\": " << memory.liveNonDeviceLocalBufferBytes << ",\n"
        << "      \"liveMappedDeviceBytes\": " << memory.liveMappedDeviceBufferBytes << ",\n"
        << "      \"liveMappedNonLocalDeviceBytes\": " << memory.liveMappedNonLocalDeviceBufferBytes << "\n"
        << "    }\n"
        << "  },\n";
}

nlohmann::json passSummary(const GpuTimingHistory& timings) {
    auto rows = nlohmann::json::array();
    for (const auto& pass : timings.passes())
        rows.push_back({{"name", pass.name}, {"samples", pass.samples},
                        {"averageMs", pass.totalMs / static_cast<double>(pass.samples)},
                        {"minMs", pass.minMs}, {"maxMs", pass.maxMs}});
    return rows;
}

nlohmann::json framePacing(const PacingSamples& pacing, const DeviceSwapchainHost& device) {
    const auto mode = !device.usesWindowSurface() ? "OFFSCREEN" :
        device.output().presentMode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "FIFO";
    const auto& h = pacing.history;
    return {{"maximumRate", pacing.maximum}, {"lastEffectiveRate", h.effective},
            {"rateChanges", h.rateChanges}, {"vsync", device.usesWindowSurface() && pacing.synchronized},
            {"presentMode", mode}, {"waitFrames", h.waitFrames}, {"waitMilliseconds", h.waitMs},
            {"presentReturnFrames", h.returnFrames}, {"presentReturnIntervalsMs", h.intervals}};
}
} // namespace

void PerformanceReport::write(const std::filesystem::path& outputPath) const {
    const auto& totals = timings.totals();
    if (!totals.samples) return;
    const double count = static_cast<double>(totals.samples);
    const double shadowAverage = totals.shadowTotalMs / count;
    const double sceneAverage = totals.sceneTotalMs / count;
    const double postAverage = totals.postProcessTotalMs / count;
    const double frameAverage = totals.frameTotalMs / count;
    // Percentiles describe the frames a user actually notices; a single stall
    // moves max without moving the mean, so both are reported.
    std::vector<double> sortedFrames(totals.frameSamplesMs.begin(),totals.frameSamplesMs.end());
    std::sort(sortedFrames.begin(), sortedFrames.end());
    const auto framePercentile = [&sortedFrames](const double percent) {
        if (sortedFrames.empty()) {
            return 0.0;
        }
        const double rank =
            percent / 100.0 * static_cast<double>(sortedFrames.size() - 1);
        const std::size_t low = static_cast<std::size_t>(rank);
        const std::size_t high =
            std::min(low + 1, sortedFrames.size() - 1);
        const double weight = rank - static_cast<double>(low);
        return sortedFrames[low] * (1.0 - weight) + sortedFrames[high] * weight;
    };
    const auto percentage = [frameAverage](const double value) {
        return frameAverage > 0.0
            ? value * 100.0 / frameAverage
            : 0.0;
    };
    std::stringstream summary;
    summary
        << std::fixed << std::setprecision(3)
        << "GPU timing samples: " << totals.samples << '\n'
        << "  Shadow: " << shadowAverage << " ms ("
        << percentage(shadowAverage) << "%)\n"
        << "  Main scene: " << sceneAverage << " ms ("
        << percentage(sceneAverage) << "%)\n"
        << "  Internal outline: " << postAverage << " ms ("
        << percentage(postAverage) << "%)\n"
        << "  Total render: " << frameAverage << " ms avg, "
        << totals.frameMinMs << " ms min, "
        << totals.frameMaxMs << " ms max\n"
        << "  Percentiles: p50 " << framePercentile(50.0)
        << " ms, p95 " << framePercentile(95.0)
        << " ms, p99 " << framePercentile(99.0) << " ms\n"
        << "  Submission per frame: "
        << (cpu.frames > 0
                ? static_cast<double>(cpu.drawCalls)
                    / static_cast<double>(cpu.frames)
                : 0.0)
        << " draws, "
        << (cpu.frames > 0
                ? static_cast<double>(cpu.descriptorSetBinds)
                    / static_cast<double>(cpu.frames)
                : 0.0)
        << " descriptor binds\n  CPU recording: "
        << (cpu.frames > 0
            ? cpu.recordingMilliseconds / cpu.frames : 0.0)
        << " ms per frame, worker passes: " << cpu.workerRecordedPasses;
    RuntimeDiagnostics::instance().print(
        "gpu", summary.str());
    if (outputPath.empty()) return;
    const std::filesystem::path parent = outputPath.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::ofstream output(outputPath, std::ios::binary);
    if (!output) {
        throw std::runtime_error(
            "Failed to create GPU timing report: "
            + outputPath.u8string());
    }
    output
        << std::fixed << std::setprecision(6)
        << "{\n"
        << "  \"format\": \"Afterglow GPU timing v1\",\n"
        << "  \"gpu\": " << std::quoted(device.info().selectedGpuName) << ",\n"
        << "  \"asset\": " << std::quoted(asset) << ",\n"
        << "  \"width\": " << device.output().extent.width << ",\n"
        << "  \"height\": " << device.output().extent.height << ",\n"
        << "  \"samples\": " << totals.samples << ",\n"
        << "  \"presentTiming\": " << device.timing().report().dump() << ",\n"
        << "  \"framePacing\": " << framePacing(pacing, device).dump() << ",\n"
        << "  \"pipelineInspection\": " << (device.inspection() ? device.inspection()->jsonReport() : "null") << ",\n"
        << "  \"runtimeTraceFrames\": " << traceFrames << ",\n"
        << "  \"gpuPassTimings\": " << passSummary(timings).dump() << ",\n"
        << "  \"deviceExecution\": " << nlohmann::json{
            {"graphicsFamily", device.info().graphicsQueueFamily},
            {"computeFamily", device.info().computeQueue ? nlohmann::json(device.info().computeQueueFamily) : nlohmann::json(nullptr)},
            {"dynamicRendering", device.info().dynamicRenderingEnabled}}.dump() << ",\n"
        << "  \"timestampPeriodNanoseconds\": "
        << device.info().timestampPeriodNanoseconds << ",\n"
        << "  \"shadowAverageMs\": " << shadowAverage << ",\n"
        << "  \"mainSceneAverageMs\": " << sceneAverage << ",\n"
        << "  \"internalOutlineAverageMs\": " << postAverage << ",\n"
        << "  \"totalAverageMs\": " << frameAverage << ",\n"
        << "  \"totalMinMs\": " << totals.frameMinMs << ",\n"
        << "  \"totalMaxMs\": " << totals.frameMaxMs << ",\n"
        << "  \"totalP50Ms\": " << framePercentile(50.0) << ",\n"
        << "  \"totalP95Ms\": " << framePercentile(95.0) << ",\n"
        << "  \"totalP99Ms\": " << framePercentile(99.0) << ",\n";
    appendCpu(output, cpu);
    appendSubmissions(output, cpu);
    appendMemory(output, device);
    output
        << "  \"resourceFrames\": ";
    resources.write(output);
    output<<",\n";
    output << "  \"sceneWidth\": " << extent.width << ",\n"
           << "  \"sceneHeight\": " << extent.height << ",\n";
    if (scene) scene->appendCaptureManifestFields(output);
    output
        << "  \"renderPath\": " << std::quoted(
               timings.pathName(path)) << "\n"
        << "}\n";
    if (!output) {
        throw std::runtime_error(
            "Failed to write GPU timing report: "
            + outputPath.u8string());
    }
    RuntimeDiagnostics::instance().print(
        "gpu", "GPU timing report: " + outputPath.u8string());
}
} // namespace azurerender::capture
