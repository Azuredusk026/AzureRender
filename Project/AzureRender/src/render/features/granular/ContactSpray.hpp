#pragma once

#include "render/features/granular/SurfaceEvolution.hpp"

namespace azurerender::granular {

// This short event history is independent of the displacement window. Seeds
// and ages are based on simulation ticks, never on the presentation rate.
class ContactSpray {
public:
    static constexpr unsigned capacity = 32;
    struct Event {
        Vec4 origin{}; // world XZ, age, lateral ejection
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
