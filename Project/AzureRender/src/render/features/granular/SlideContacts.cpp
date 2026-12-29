#include "render/features/granular/SurfaceEvolution.hpp"

#include <algorithm>
#include <cmath>

namespace azurerender::granular {
namespace {
float dot(Vec2 a, Vec2 b) { return a[0] * b[0] + a[1] * b[1]; }

Vec2 offset(Vec2 a, Vec2 b) { return {a[0] - b[0], a[1] - b[1]}; }

Vec2 footAxis(const scene::SurfaceContacts::Sole& f) {
    return {f.forefoot[0] - f.heel[0], f.forefoot[2] - f.heel[2]};
}
} // namespace

void traceSlide(const History& last, const scene::SurfaceContacts& contact, Evolution& step) {
    auto& push = step.push;
    auto& support = step.next.slide;
    const auto& position = step.next.position;
    const Vec2 delta = offset(position, last.position);
    const float span = std::sqrt(dot(delta, delta));
    if (span < .0001F) return;
    push.track = {last.position[0], last.position[1], position[0], position[1]};
    const Vec2 direction{delta[0] / span, delta[1] / span};
    const Vec2 side{-direction[1], direction[0]};
    support.heading = direction;

    // Outward weight transfer follows the change of heading. Normalise by
    // elapsed simulation time, then damp pressure over successive contacts.
    const float dt = static_cast<float>(step.passes) / stepsPerSecond;
    const float turn = dot(last.slide.heading, side) * contact.speed / dt;
    const float transfer = std::clamp(turn * .056F, -.43F, .43F);
    const float response = 1.F - std::exp(-dt / .074F);
    bool hasGeometry = false;
    for (unsigned i = 0; i != 2; ++i) {
        const auto& shoe = contact.soles[i];
        const Vec2 axis = footAxis(shoe);
        const float length = std::sqrt(dot(axis, axis));
        if (!(length > .005F)) continue;
        hasGeometry = true;
        if (!shoe.down) continue;
        const Vec2 center{shoe.heel[0] + .48F * axis[0], shoe.heel[2] + .48F * axis[1]};
        const Vec2 relative = offset(center, position);
        const auto& before = last.slide.feet[i];
        const float outside = dot(relative, side) < 0.F ? -1.F : 1.F;
        const float angle = std::abs(dot(axis, side)) / length;
        const float lead = std::clamp(dot(relative, direction), -.42F, .42F);
        const float target = std::clamp(.67F + contact.speed * .048F + .41F * lead
                                        + outside * transfer, .38F, 1.45F);
        // Never draw a line back to a swinging foot after contact is lost.
        const auto start = before.load > 0 ? before.center : center;
        const float load = before.load + (target - before.load) * response;
        support.feet[i] = {center, load};
        (i ? push.second : push.first) = {start[0], start[1], center[0], center[1]};
        push.runners[i] = load;
        push.runners[i + 2] = outside * std::clamp(.103F + .43F * length * angle + .022F * load,
                                                   .1F, .215F);
        push.shift[2] |= Groove | SoleTracks;
    }
    // A rigid contact without a skeleton still sweeps the body path.
    if (!hasGeometry) push.shift[2] |= Groove;
}
} // namespace azurerender::granular
