#include "render/ClusteredLightGrid.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>
using namespace azurerender;
namespace {
void checkSharing() {
    ClusteredLightGrid grid({16, 9, 24, .1F, 100.F});
    std::vector<RenderLight> lights(4);
    for (auto& light : lights) {
        light.shape.type = LightKind::Directional;
        light.shape.receivers.surfaces = true;
        light.shape.receivers.characters = true;
    }
    grid.assign(lights);
    std::vector<std::array<std::uint32_t, 2>> ranges;
    std::vector<std::uint32_t> indices;
    grid.gpuReceiverData(ranges, indices);
    if (indices != std::vector<std::uint32_t>{0, 1, 2, 3})
        throw std::runtime_error("Identical ordered ranges should share one payload");
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto range = ranges[i];
        if ((i % 4 == 3) ? range[1] != 0 : (range[0] != 0 || range[1] != 4))
            throw std::runtime_error("Inconsistent shared offsets");
    }
}
std::size_t check(ClusteredLightGrid& grid, const std::vector<RenderLight>& lights) {
    grid.assign(lights);
    std::size_t unpacked = 0;
    const auto& [h, indices] = grid.gpuReceiverData();
    if (h.size() != grid.clusterCount() * 4)
        throw std::runtime_error("Every cluster must expose four ordered receiver ranges");
    const auto& d = grid.desc();
    for (unsigned z = 0; z < d.z; ++z)
        for (unsigned y = 0; y < d.y; ++y)
            for (unsigned x = 0; x < d.x; ++x) {
                const auto cell = (z * d.y + y) * d.x + x;
                const auto& all = grid.indicesFor(x, y, z);
                for (unsigned category = 0; category < 4; ++category) {
                    std::vector<std::uint32_t> expected;
                    for (auto index : all) {
                        const auto& s = lights[index].shape;
                        const bool blend = s.characterResponse.isColorBlend();
                        const bool include = category == 0   ? s.receivers.surfaces
                                             : category == 1 ? s.receivers.characters
                                             : category == 2
                                                 ? (blend ? s.receivers.characters : s.receivers.surfaces)
                                                 : blend && s.receivers.characters;
                        if (include) expected.push_back(index);
                    }
                    unpacked += expected.size();
                    const auto range = h[cell * 4 + category];
                    if (std::size_t(range[0]) + range[1] > indices.size())
                        throw std::runtime_error("Receiver range outside live index prefix");
                    const std::vector<std::uint32_t> actual(indices.begin() + range[0],
                                                            indices.begin() + range[0] + range[1]);
                    if (actual != expected)
                        throw std::runtime_error(
                            "Receiver filtering must exactly preserve original light order and blend override");
                }
            }
    return unpacked;
}

void checkIndexBudget() {
    ClusteredLightGrid grid({16, 9, 24, .1F, 100.F});
    const auto checkBudget = [&](int count, std::size_t original, std::size_t budget) {
        std::vector<RenderLight> lights(count);
        for (int i = 0; i < count; ++i) {
            auto& light = lights[i];
            light.stableId = i;
            light.clusterPosition[0] = float(2 * (i % 8) + 1 - 8) / 8;
            light.clusterPosition[1] = float(2 * ((i / 8) % 4) + 1 - 4) / 4;
            light.clusterPosition[2] = 10;
            light.radius = count == 1 ? .01F : 2.F;
            if (i < 32) continue;
            light.shape.type = LightKind::Spot;
            light.shape.falloff = LightFalloff::RangePower;
            light.shape.receivers.surfaces = false;
            auto& response = light.shape.characterResponse;
            response.present = true;
            response.schemaVersion = 3;
            response.projectedDistance = true;
            response.order = count - i;
        }
        LightBuffer buffer;
        buffer.setLights(lights);
        const auto unpacked = check(grid, buffer.lights());
        const auto packed = grid.gpuReceiverData().indices.size();
        std::cout << count << " lights, " << unpacked << " references, " << packed << " stored indices\n";
        if (unpacked != original || packed > budget)
            throw std::runtime_error("Unexpected receiver coverage or index replication");
    };
    checkBudget(1, 12, 2);
    checkBudget(32, 2664, 792);
    checkBudget(34, 23400, 2600);
}

void checkVariedMembership() {
    ClusteredLightGrid grid({16, 9, 24, .1F, 100.F});
    std::mt19937 rng(124);
    std::vector<RenderLight> lights(34);
    for (unsigned trial = 0; trial < 16; ++trial) {
        for (auto& light : lights) {
            light.clusterPosition[0] = float(rng() % 40) / 16 - 1.25F;
            light.clusterPosition[1] = float(rng() % 40) / 16 - 1.25F;
            light.clusterPosition[2] = 1 + float(rng() % 30);
            light.radius = .1F + float(rng() % 12);
            light.shape.receivers.surfaces = rng() % 2 != 0;
            light.shape.receivers.characters = rng() % 2 != 0;
            auto& response = light.shape.characterResponse;
            response.present = rng() % 7 == 0;
            response.schemaVersion = 3;
            response.projectedDistance = rng() % 2 != 0;
        }
        check(grid, lights);
        const auto& data = grid.gpuReceiverData();
        const auto* storage = data.headers.data();
        lights.front().intensity += 1;
        check(grid, lights);
        if (grid.gpuReceiverData().headers.data() != storage ||
            grid.referenceCount() != grid.gpuIndexData().size())
            throw std::runtime_error("Unchanged membership must retain storage and reference count");
    }
    try {
        grid.configure({1U << 31, 1U << 31, 4});
        throw std::runtime_error("Unaddressable header range was accepted");
    } catch (const std::length_error&) {
        if (grid.clusterCount() != 16 * 9 * 24) throw std::runtime_error("Rejected size changed the grid");
        check(grid, lights);
    }
}
} // namespace
int main() try {
    checkSharing();
    checkIndexBudget();
    checkVariedMembership();
    ClusteredLightGrid grid({4, 3, 8, .1F, 100.F});
    std::vector<RenderLight> lights;
    for (unsigned blend = 0; blend < 2; ++blend)
        for (unsigned mask = 0; mask < 4; ++mask) {
            RenderLight l;
            l.radius = 20;
            l.viewSpaceBounds = true;
            l.viewPosition = {0, 0, 10};
            l.clusterPosition[2] = 10;
            l.shape.receivers.surfaces = (mask & 1) != 0;
            l.shape.receivers.characters = (mask & 2) != 0;
            if (blend) {
                l.shape.characterResponse.present = true;
                l.shape.characterResponse.schemaVersion = 3;
                l.shape.characterResponse.projectedDistance = true;
            }
            lights.push_back(l);
        }
    check(grid, lights);
    check(grid, lights);
    for (unsigned step = 0; step < 10; ++step) {
        if (step == 0) lights[0].shape.receivers.surfaces = true;
        if (step == 1) lights[1].shape.receivers.characters = true;
        if (step == 2) lights[2].shape.characterResponse.present = true;
        if (step == 3) lights[2].shape.characterResponse.schemaVersion = 3;
        if (step == 4) lights[2].shape.characterResponse.projectedDistance = true;
        if (step == 5) lights[2].shape.characterResponse.projectedDistance = false;
        if (step == 6) std::reverse(lights.begin(), lights.end());
        if (step == 7) lights.pop_back();
        if (step == 8) {
            auto d = grid.desc();
            d.x = 8;
            grid.configure(d);
        }
        if (step == 9) lights.clear();
        check(grid, lights);
        check(grid, lights);
    }
    std::cout << "Four receiver ranges preserve all masks, blend overrides, order and invalidations\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
