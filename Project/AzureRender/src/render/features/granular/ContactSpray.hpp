#pragma once

#include "render/features/granular/SurfaceEvolution.hpp"

namespace azurerender::granular {

// This short event history is independent of the displacement window. Seeds
// and ages are based on simulation ticks, never on the presentation rate.
class ContactSpray {
public:
    // 30 pairs/s with a maximum lifetime of .82 s, plus interleaved steps.
    static constexpr unsigned capacity = 64;
    struct Event {
        Vec4 origin{}; // world XZ, age, ejection (0 radial, 1 bilateral, signed shoe half-width)
        Vec4 motion{}; // direction XZ, energy, seed
    };
    void advance(const Evolution&, float speed);
    unsigned count() const { return count_; }
    const auto& events() const { return events_; }
private:
    std::array<Event, capacity> events_{};
    unsigned count_ = 0;
    std::int64_t lastSlide_ = -1;
};
} // namespace azurerender::granular
