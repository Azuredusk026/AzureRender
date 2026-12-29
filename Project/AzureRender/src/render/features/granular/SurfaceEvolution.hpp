#pragma once

#include "scene/GranularSurface.hpp"
#include "scene/SurfaceContacts.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace azurerender::granular {

using Vec2 = std::array<float, 2>;
using Vec4 = std::array<float, 4>;
using Tile = std::array<int, 2>;
constexpr int resolution = 800;
constexpr int cellsPerMeter = 40;
constexpr int stepsPerSecond = 120;
constexpr int windowRadius = resolution / (2 * cellsPerMeter);

// Packed push constants shared with granular_evolve.comp. A zero vector for
// a sole's direction denotes no contact. Track ends are world XZ coordinates.
struct EvolutionPush {
    std::array<int, 4> shift{}; // previous texel offset, flags, resolution
    Vec4 origin{};              // lower left boundary, diffusivity, retention
    Vec4 first{}, second{};
    Vec4 track{};
    Vec4 pulse{};               // centre, radius, amplitude
    Vec4 depth{};               // indentation, landing, wave wake width, texel span
};
static_assert(sizeof(EvolutionPush) == 112);

struct SurfaceInput {
    double seconds = 0;
    Vec2 position{};
    scene::SurfaceContacts contacts{};
};

struct History {
    std::int64_t tick = -1;
    Tile center{}; // window in integer metres, also the mesh origin
    Vec2 position{};
    std::array<bool, 2> planted{};
    std::uint64_t landings = 0;
    bool grounded = false;
    bool sliding = false;
    unsigned buffer = 0;
};

enum Write : int { Reset = 1, Groove = 2, Landing = 4 };

struct Evolution {
    History next;
    EvolutionPush push;
    unsigned passes = 0;
    EvolutionPush substep(unsigned index) const;
};

// Advance from the most recent *submitted* state. Repreparing a frame or
// abandoning a command buffer must leave contacts and history untouched.
Evolution evolve(const History&, const SurfaceInput&, const scene::GranularSurface&);

} // namespace azurerender::granular
