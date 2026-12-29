#pragma once
#include "render/ObjectShadow.hpp"
#include "render/local_shadows/PointShadow.hpp"

namespace azurerender::mesh {
// Capture changes in the submitted projection set. Bound memory even if the
// application animates its lights indefinitely. Never count a discarded frame.
struct ShadowSubmissions {
    struct Run {
        std::array<std::uint64_t, kObjectShadowCapacity> ids{};
        unsigned filter = 0, points = 0, spots = 0, objects = 0;
        std::uint64_t frames = 0;
        bool same(const Run& rhs) const noexcept {
            return ids == rhs.ids && filter == rhs.filter && points == rhs.points &&
                   spots == rhs.spots && objects == rhs.objects;
        }
    };
    std::array<Run, 32> runs{};
    Run pending{};
    unsigned count = 0;
    std::uint64_t overflowFrames = 0;

    void prepare() noexcept { pending = {}; }
    void schedule(unsigned filter, const std::vector<ObjectShadowPage>& pages) {
        pending.filter = filter;
        for (const auto& p : pages) {
            auto& mask = local_shadows::point(p) ? pending.points
                       : local_shadows::local(p) ? pending.spots : pending.objects;
            mask |= 1U << p.page;
        }
        pending.frames = 1;
    }
    void submit() noexcept {
        if (!pending.frames) return;
        if (!overflowFrames && count && runs[count - 1].same(pending))
            ++runs[count - 1].frames;
        else if (count < runs.size()) runs[count++] = pending;
        else ++overflowFrames;
        pending = {};
    }
};
} // namespace azurerender::mesh
