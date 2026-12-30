#include "render/features/granular/ContactSpray.hpp"

#include <algorithm>
#include <cmath>

namespace azurerender::granular {
void ContactSpray::advance(const Evolution& step, float speed) {
    if (step.push.shift[2] & Reset) {
        count_ = 0;
        lastSlide_ = -1;
        return;
    }
    if (!step.passes) return;
    unsigned remaining = 0;
    for (unsigned i = 0; i < count_; ++i) {
        auto e = events_[i];
        e.origin[2] += step.passes / float(stepsPerSecond);
        if (e.origin[2] < .82F) events_[remaining++] = e;
    }
    count_ = remaining;
    const float seed = static_cast<float>(step.next.tick % 7919);
    const auto add = [&](Vec4 contact, float strength, float side, float offset) {
        if (count_ == capacity) return;
        events_[count_++] = {{contact[0], contact[1], 0, side},
                             {contact[2], contact[3], strength, seed + offset}};
    };
    if (step.push.shift[2] & Landing)
        add({step.push.track[0], step.push.track[1], 0, 1}, step.push.depth[1] * 1.48F, 0, .61F);
    if (step.push.shift[2] & Groove) {
        if (lastSlide_ >= 0 && step.next.tick - lastSlide_ < 4) return;
        const auto& p = step.push.track;
        const float dx = p[2] - p[0], dz = p[3] - p[1], length = std::hypot(dx, dz);
        if (length < .002F) return;
        const float energy = std::clamp(speed / 5.3F, .32F, 1.35F);
        if (step.push.shift[2] & SoleTracks) {
            const auto& pressure = step.push.runners;
            for (unsigned i = 0; i != 2; ++i) {
                if (pressure[i] <= 0) continue;
                const auto& foot = i ? step.push.second : step.push.first;
                add({foot[2], foot[3], dx / length, dz / length},
                    energy * std::min(1.16F, .26F + .76F * pressure[i]), pressure[i + 2],
                    i ? .43F : .17F);
            }
        } else {
            add({p[2], p[3], dx / length, dz / length}, energy, 1, 0);
        }
        lastSlide_ = step.next.tick;
    } else if (speed > .4F) {
        const float strength = std::clamp(.25F + speed * .105F, .33F, .88F);
        for (unsigned i = 0; i < step.next.prints.size(); ++i) {
            const auto& foot = step.next.prints[i];
            const auto release = foot.start + foot.loadingTicks / 3;
            // Emit once as the shoe takes weight, even if several ticks
            // were recorded in the same frame.
            if (foot.loadingTicks && release > step.next.tick - step.passes && release <= step.next.tick)
                add(foot.pose, strength, 0, i ? .43F : .17F);
        }
    }
}
} // namespace azurerender::granular
