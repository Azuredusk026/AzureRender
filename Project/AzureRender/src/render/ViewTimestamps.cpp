#include "render/ViewTimestamps.hpp"
#include "rhi/VulkanResult.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
struct Stamp {
    std::uint64_t ticks = 0;
    std::uint64_t available = 0;
};
}

ViewTimestamps::ViewTimestamps(std::size_t slots, ViewQueryDispatch api) : api_(api), slots_(slots) {
    if (!slots || !api.create || !api.read || !api.destroy)
        throw std::invalid_argument("Invalid view timestamp configuration");
}

ViewTimestamps::~ViewTimestamps() { close(); }

void ViewTimestamps::open(VkDevice device, std::uint32_t validBits, double periodNs, bool perPass) {
    if (!validBits) return;
    if (!device || validBits > 64 || !std::isfinite(periodNs) || periodNs <= 0)
        throw std::invalid_argument("Invalid timestamp device limits");
    if (device_) {
        if (device != device_ || (perPass && !perPass_))
            throw std::logic_error("Timestamp pool configuration requires device retirement");
        return;
    }

    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = frameQueries + (perPass ? 2 * maxPasses : 0);
    device_ = device;
    perPass_ = perPass;
    mask_ = std::numeric_limits<std::uint64_t>::max() >> (64 - validBits);
    tickMs_ = periodNs * 1.e-6;
    try {
        for (auto& slot : slots_) {
            VkQueryPool handle = VK_NULL_HANDLE;
            rhi::vkCheck(api_.create(device_, &info, nullptr, &handle), "vkCreateQueryPool(timestamp)");
            slot.pool = handle;
        }
    } catch (...) {
        close();
        throw;
    }
}

void ViewTimestamps::close() noexcept {
    for (auto& slot : slots_) {
        if (slot.pool) api_.destroy(device_, slot.pool, nullptr);
        slot = {};
    }
    device_ = VK_NULL_HANDLE;
    perPass_ = false;
}

ViewRecordingTimestamps ViewTimestamps::prepare(std::size_t slot, bool perPass) {
    auto& state = slots_.at(slot);
    if (state.pending) throw std::logic_error("Cannot reuse a pending timestamp slot");
    state.names.clear();
    if (!state.pool) return {};
    if (perPass && !perPass_) throw std::logic_error("No pass timestamps allocated for this view");
    return {state.pool, frameQueries, perPass ? maxPasses : 0, perPass ? &state.names : nullptr};
}

void ViewTimestamps::submitted(std::size_t slot, SubmittedView tag) noexcept {
    auto& state = slots_[slot];
    state.pending = tag;
    state.queriesIssued = state.pool != VK_NULL_HANDLE;
}

std::optional<std::size_t> ViewTimestamps::oldest() const noexcept {
    std::optional<std::size_t> result;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        const auto& pending = slots_[i].pending;
        if (pending && (!result || pending->frame < slots_[*result].pending->frame)) result = i;
    }
    return result;
}

std::optional<ViewTimings> ViewTimestamps::retire(std::size_t slot) {
    auto& state = slots_.at(slot);
    if (!state.pending) return std::nullopt;
    ViewTimings sample;
    sample.submission = *state.pending;
    if (state.queriesIssued) {
        if (state.names.size() > (perPass_ ? maxPasses : 0))
            throw std::logic_error("Recorded more passes than the timestamp pool supports");
        const auto read = [&](std::uint32_t start, std::uint32_t count, Stamp* dest) {
            const auto result = api_.read(device_, state.pool, start, count, count * sizeof(Stamp), dest,
                                          sizeof(Stamp), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
            if (result != VK_NOT_READY) rhi::vkCheck(result, "vkGetQueryPoolResults(timestamp)");
            return result == VK_SUCCESS;
        };
        const auto ms = [&](Stamp a, Stamp b) {
            return a.available && b.available ? static_cast<double>((b.ticks - a.ticks) & mask_) * tickMs_ : -1.;
        };
        std::array<Stamp, frameQueries> points{};
        const bool ready = read(0, frameQueries, points.data());
        sample.frameMs = ms(points[0], points[3]);
        sample.shadowMs = ms(points[0], points[1]);
        sample.sceneMs = ms(points[1], points[2]);
        sample.postMs = ms(points[2], points[3]);
        sample.complete = ready && sample.frameMs >= 0 && sample.shadowMs >= 0 && sample.sceneMs >= 0 && sample.postMs >= 0;
        if (!state.names.empty() && (sample.complete || sample.submission.inspected)) {
            std::array<Stamp, 2 * maxPasses> passes{};
            read(frameQueries, static_cast<std::uint32_t>(2 * state.names.size()), passes.data());
            sample.passes.reserve(state.names.size());
            for (std::size_t i = 0; i < state.names.size(); ++i)
                sample.passes.push_back({std::move(state.names[i]), ms(passes[2 * i], passes[2 * i + 1])});
        }
    }
    state.pending.reset();
    return sample;
}
} // namespace azurerender
