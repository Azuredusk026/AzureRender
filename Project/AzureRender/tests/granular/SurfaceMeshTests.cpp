#include "assets/GltfLoader.hpp"
#include "render/features/granular/ContactSpray.hpp"
#include "render/features/granular/HeightGrid.hpp"
#include "render/features/granular/SurfaceMesh.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {
using namespace azurerender;
using namespace granular;
using Index = std::uint32_t;

void check(bool condition, const char* why) {
    if (!condition) throw std::runtime_error(why);
}

template<class F> void reject(F action) {
    try { action(); } catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Invalid input accepted");
}

void heightMap() {
    check(readHeightGrid(nullptr).samples.size() == 4, "Flat plane");
    LoadedAsset mesh;
    for (int z = 0; z != 3; ++z)
        for (int x = 0; x != 3; ++x)
            mesh.vertices.push_back({{x * .5F - 8, x * .25F + z * 1.F, z * .5F + 2}});
    std::reverse(mesh.vertices.begin(), mesh.vertices.end());
    const auto result = readHeightGrid(&mesh);
    check(result.chart == Vec4{-8, 2, 2, 3}, "Height chart");
    check(result.samples[4] == Vec4{1.25F, .5F, 2.F, 0}, "Height and gradients");
    auto& middle = mesh.vertices[4].position;
    middle[0] += .08F;
    reject([&] { readHeightGrid(&mesh); });
    middle = mesh.vertices[2].position;
    reject([&] { readHeightGrid(&mesh); });
    middle[1] = std::numeric_limits<float>::infinity();
    reject([&] { readHeightGrid(&mesh); });
    mesh.vertices.pop_back();
    reject([&] { readHeightGrid(&mesh); });
}

void history() {
    SurfaceInput input;
    scene::GranularSurface settings;
    input.contacts.grounded = true;
    input.contacts.soles[1] = {{-.12F, 0, -.08F}, {-.12F, 0, .14F}, true};
    auto initial = evolve({}, input, settings);
    check(initial.passes == 1 && initial.push.shift[2] == Reset && initial.push.second[3] == 1,
          "Initial contact and reset");
    Activity activity;
    auto before = activity.update(initial);
    check(before.active(-1, 0) && before.active(0, -1), "Treatment crossing negative tile");
    auto retained = evolve(initial.next, input, settings);
    check(retained.passes == 0 && retained.next.buffer == initial.next.buffer &&
          activity.update(retained).mask == before.mask, "Zero-delta redraw");
    input.position = {-2.5F, 2.F};
    input.seconds = .025;
    auto advance = evolve(initial.next, input, settings);
    check(advance.next.center == Tile{-3,0} && advance.passes == 3 &&
          advance.push.second == initial.push.second && advance.push.runners[2] > initial.push.runners[2],
          "Whole-metre shift and held sole");
    check(advance.substep(0).shift[0] == -120 && !advance.substep(1).shift[0], "Shift applied twice");
    Activity abandoned = activity;
    check(abandoned.update(advance).active(2, 0) && activity.update(retained).mask == before.mask,
          "Discarded frame mutated the active tiles");
    auto shift = retained;
    shift.next.center = {10, -9};
    Activity edge = activity;
    auto border = edge.update(shift);
    check(border.active(-10, 9) && !border.active(-11, 9), "Tile migration retained an evicted edge");
    check(!edge.update(retained).active(-1, 0), "Returning restored discarded tiles");
    auto expiry = retained;
    expiry.next.tick += 36 * stepsPerSecond;
    check(edge.update(expiry).active(0, 0), "Premature tile retirement");
    ++expiry.next.tick;
    check(edge.update(expiry).mask.none(), "Expired tiles were retained");
    const auto retry = evolve(initial.next, input, settings);
    check(advance.next.buffer == retry.next.buffer && advance.push.shift == retry.push.shift, "Retry parity");
    input.seconds = .05;
    input.contacts.landings = 1;
    input.contacts.impactSpeed = 4.2F;
    auto landing = evolve(advance.next, input, settings);
    check(landing.substep(2).shift[2] == Landing && !landing.substep(0).shift[2], "Landing stamped twice");
    input.contacts = {};
    input.seconds = 0;
    auto seek = evolve(landing.next, input, settings);
    check(seek.push.shift[2] == Reset && activity.update(seek).mask.none(), "Seek retained an imprint");
    input.seconds = 2;
    check(evolve(seek.next, input, settings).passes == 1, "Time gap caused an unbounded step");
    input.seconds = std::numeric_limits<double>::quiet_NaN();
    reject([&] { evolve(seek.next, input, settings); });
}

void footPressure() {
    SurfaceInput input;
    input.contacts.grounded = true;
    input.contacts.speed = 2.2F;
    auto& left = input.contacts.soles[0];
    auto& right = input.contacts.soles[1];
    left = {{-.12F,0,-.1F}, {-.12F,0,.1F}, true};
    right = {{.12F,0,-.1F}, {.12F,0,.1F}, false};
    History last;
    ContactSpray dust;
    auto at = [&](int tick) {
        input.seconds = double(tick) / stepsPerSecond;
        return evolve(last, input, {});
    };
    auto advance = [&](int tick) {
        const auto step = at(tick);
        dust.advance(step, input.contacts.speed);
        last = step.next;
        return step;
    };
    const auto first = advance(0);
    check(first.push.runners[0] > 0 && first.push.runners[0] < .03F &&
          first.push.runners[1] == 0 && first.push.runners[2] == 0, "Heel should touch first");
    left.heel[0] += .02F;
    left.forefoot[0] += .02F;
    const auto middle = advance(10);
    check(middle.push.runners[0] > .8F && middle.push.runners[1] < .2F &&
          middle.push.first == first.push.first && last.shoes[0].segment[0] == left.heel[0],
          "Bed print moved with the ankle or failed to roll");
    check(middle.substep(0).runners[0] < middle.substep(6).runners[0] &&
          middle.substep(6).runners[0] < middle.push.runners[0], "Load did not advance on fixed ticks");
    check(dust.count() == 1 && advance(10).passes == 0 && dust.count() == 1, "Paused stance emitted dust");
    const auto full = advance(24);
    check(full.push.runners == Vec4{1,1,0,0} && dust.count() == 1, "Sustained pressure repeated the kick");

    // Walking into idle may keep the contact flag set across the blend.
    auto stop = input;
    stop.contacts.speed = 0;
    auto& foot = stop.contacts.soles[0];
    foot.heel[0] += .32F;
    foot.forefoot[0] += .32F;
    stop.seconds = 26. / stepsPerSecond;
    const auto shift = evolve(last, stop, {});
    check(shift.push.first == Vec4{} && shift.next.shoes[0].shifting,
          "An old mark was still held after the foot moved away");
    stop.seconds = 28. / stepsPerSecond;
    const auto planted = evolve(shift.next, stop, {});
    check(planted.push.first[0] == foot.heel[0] && planted.push.runners[0] > 0 &&
          planted.push.runners[0] == planted.push.runners[1] && planted.push.runners[0] < .02F,
          "A stationary foot failed to take weight at its new location");

    left.down = false;
    right.down = true;
    right.toeRise = -.065F;
    const auto abandoned = at(27);
    const auto transfer = advance(27);
    check(transfer.substep(1).runners == full.push.runners &&
          transfer.push.runners == abandoned.push.runners && transfer.push.first == Vec4{} &&
          transfer.push.runners[2] == 0 && transfer.push.runners[3] > 0,
          "Foot transfer applied early or ignored contact tilt");
    check(last.shoes[0].load[0] > 0 && last.shoes[0].load[0] < 1, "Support snapped off at release");
    advance(41);
    check(last.shoes[0].load == Vec2{} && dust.count() == 2, "Release or single-kick cadence");
    input.contacts.grounded = false;
    advance(43);
    check(!last.prints[1].loadingTicks, "Airborne foot kept writing");
    input.contacts.grounded = true;
    input.contacts.speed = 5.F;
    right.toeRise = 0;
    const auto fast = advance(44);
    check(fast.push.runners[3] > fast.push.runners[2] && advance(53).push.runners[2] == 1,
          "Running strike missed its short stance");
    input.position = {20.F, 0};
    const auto reset = advance(54);
    check(reset.passes == 1 && reset.push.runners == fast.push.runners && !dust.count(),
          "Teleport carried old pressure");
}

void slideContacts() {
    SurfaceInput input;
    auto& contact = input.contacts;
    contact.grounded = contact.motion.sliding = true;
    contact.speed = 6;
    auto previous = evolve({}, input, {}).next;
    auto segment = [&](int i, float x, float z) {
        input.seconds = i / 60.;
        input.position = {x,z};
        contact.soles[0] = {{x-.16F,0,z+.1F},{x-.16F,0,z-.1F},true};
        contact.soles[1] = {{x+.10F,0,z+.1F},{x+.22F,0,z-.1F},true};
        return evolve(previous,input,{});
    };
    const auto entry = segment(1,0,-.1F);
    check(entry.push.shift[2] == (Groove|SoleTracks) && entry.push.first[0] == entry.push.first[2],
          "Entry must start under the shoe");
    check(entry.push.runners[2] < 0 && entry.push.runners[3] > -entry.push.runners[2],
          "A sideways shoe must displace a wider strip");
    check(entry.substep(0).first == Vec4{} && entry.substep(0).runners == Vec4{},
          "A multi-tick sweep must only deposit once");
    previous = entry.next;
    const auto turn = segment(2,.067F,-.18F);
    ContactSpray particles;
    particles.advance(turn, contact.speed);
    const auto& pair = particles.events();
    check(particles.count() == 2 && pair[0].origin[0] == turn.push.first[2] &&
          pair[1].origin[1] == turn.push.second[3] && pair[0].origin[3] < 0 &&
          pair[1].origin[3] > 0 && pair[0].motion[2] > pair[1].motion[2],
          "Spray must emerge from the two loaded soles and follow the turn");
    check(turn.push.runners[0] > turn.push.runners[1] && turn.push.runners[0] > entry.push.runners[0],
          "Outside shoe must take more load in a turn");
    check(turn.push.first[0] == entry.push.first[2] && turn.push.second[1] == entry.push.second[3],
          "Segments must share the previous contact");
    previous = turn.next;
    contact.soles[0].down = contact.soles[1].down = false;
    input.seconds = .05;
    input.position[1] -= .1F;
    const auto free = evolve(previous,input,{});
    check(!(free.push.shift[2] & Groove), "Airborne shoes cannot sweep the body path");
    previous = free.next;
    const auto restart = segment(4,.12F,-.36F);
    check(restart.push.first[1] == restart.push.first[3], "Lifted foot drew a connecting line");
}

void spray() {
    ContactSpray dust;
    SurfaceInput input;
    scene::GranularSurface settings;
    input.contacts.grounded = input.contacts.motion.sliding = true;
    input.contacts.speed = 6;
    auto history = evolve({}, input, settings).next;
    for (int tick = 1; tick <= 120; ++tick) {
        input.seconds = tick / 120.;
        input.position = {0, -6.F * static_cast<float>(input.seconds)};
        const auto step = evolve(history, input, settings);
        dust.advance(step, input.contacts.speed);
        history = step.next;
    }
    check(dust.count() == 24, "Spray event lifetime or cadence");
    const auto& first = dust.events()[0];
    const float age = first.origin[2];
    check(first.origin[3] == 1 && first.motion[1] == -1, "Slide emission direction");
    dust.advance(evolve(history, input, settings), 6);
    check(first.origin[2] == age && dust.count() == 24, "Paused spray changed");
    input.seconds = 0;
    dust.advance(evolve(history, input, settings), 6);
    check(!dust.count(), "Seek retained spray");
}

// Each internal edge has two opposite directed uses. Collinear but split
// edges are intentionally different keys, so a T-junction fails this check.
void geometry() {
    Refinement tiles;
    for (int z = -9; z <= 9; ++z)
        for (int x = -9; x <= 9; ++x)
            if ((x + z) % 3 == 0 && std::abs(z) < 3)
                tiles.mask.set((z + localRadius) * localSide + x + localRadius);
    std::vector<Index> indices(maxIndices + 1, ~Index{0});
    const Tile unused{1000, 1000};
    std::vector<Tile> origins(maxInstances + 1, unused);
    writeTemplates(indices.data(), origins.data());
    check(indices[fixedIndices - 1] != ~Index{0} && indices[fixedIndices] == ~Index{0}, "Index template size");
    check(origins[0] == Tile{} && origins[fineStart - 1] != unused && origins[fineStart] == unused,
          "Outer block origin range");
    const auto draws = writeLocalGrid(indices.data(), origins.data(), tiles);
    check(draws[1].instanceCount == tiles.mask.count(), "Expected one instance per refined tile");
    check(indices[fixedIndices + draws.back().indexCount] == ~Index{0}, "Local grid overrun");
    constexpr int extent = 2 * outerRadius * tileUnits;
    std::vector<std::uint64_t> edges;
    auto x = [](Index v) { return static_cast<int>(v & coordinateMask); };
    auto z = [](Index v) { return static_cast<int>(v >> coordinateBits); };
    std::int64_t area = 0;
    unsigned boundary = 0;
    const auto edge = [&](Index a, Index b) {
        if ((x(a) == x(b) && (x(a) == 0 || x(a) == extent)) ||
            (z(a) == z(b) && (z(a) == 0 || z(a) == extent))) ++boundary;
        else if (std::abs(x(a) - extent/2) <= (localRadius + 1) * tileUnits &&
                 std::abs(z(a) - extent/2) <= (localRadius + 1) * tileUnits &&
                 std::abs(x(b) - extent/2) <= (localRadius + 1) * tileUnits &&
                 std::abs(z(b) - extent/2) <= (localRadius + 1) * tileUnits)
            edges.push_back((std::uint64_t(std::min(a, b)) << 32) | (std::uint64_t(std::max(a, b)) << 1) | (a < b));
    };
    unsigned count = 0;
    for (const auto& draw : draws) {
        check(draw.indexCount % 3 == 0 && draw.firstIndex + draw.indexCount <= maxIndices, "Index range");
        check(draw.firstInstance + draw.instanceCount <= maxInstances, "Instance range");
        count += draw.indexCount * draw.instanceCount;
        for (unsigned instance = 0; instance < draw.instanceCount; ++instance) {
            const auto& tile = origins[instance + draw.firstInstance];
            const auto translate = [&](unsigned i) {
                auto v = indices[draw.firstIndex + i];
                int u = x(v) + tile[0] * tileUnits, w = z(v) + tile[1] * tileUnits;
                check(u >= 0 && u <= extent && w >= 0 && w <= extent, "Invalid instance vertex");
                return (Index(w) << coordinateBits) | Index(u);
            };
            for (unsigned i = 0; i < draw.indexCount; i += 3) {
                auto a = translate(i), b = translate(i+1), c = translate(i+2);
                const int cross = (z(b) - z(a)) * (x(c) - x(a)) - (x(b) - x(a)) * (z(c) - z(a));
                check(cross > 0, "Inverted triangle");
                area += cross;
                edge(a, b); edge(b, c); edge(c, a);
            }
        }
    }
    check(boundary == 16 * outerRadius && area == 2 * extent * extent, "Missing area or boundary");
    std::sort(edges.begin(), edges.end());
    check(edges.size() % 2 == 0, "Odd edge count");
    for (std::size_t i = 0; i < edges.size(); i += 2)
        check((edges[i] ^ edges[i + 1]) == 1 && (i == 0 || edges[i - 1] < edges[i]), "Unmatched edge");
    check(count / 3 == 413472 && edges.size() / 2 == 109256, "Instancing changed mesh topology");
    tiles.mask.set();
    const auto all = writeLocalGrid(indices.data(), origins.data(), tiles);
    check(all[1].instanceCount == localTiles && !all.back().indexCount && origins.back() == unused, "Full mask");
    tiles.mask.reset();
    const auto empty = writeLocalGrid(indices.data(), origins.data(), tiles);
    check(!empty[1].instanceCount && empty.back().indexCount == 24 * localTiles, "Empty mask");
    constexpr auto bytes = maxIndices * sizeof(Index) + maxInstances * sizeof(Tile);
    static_assert(bytes < 1024 * 1024);
    std::cout << count / 3 << " triangles, " << edges.size()/2 << " local joins, "
              << bytes << " bytes per slot for indices and instance data\n";
}
} // namespace

int main() {
    try {
        history();
        footPressure();
        slideContacts();
        spray();
        heightMap();
        geometry();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
