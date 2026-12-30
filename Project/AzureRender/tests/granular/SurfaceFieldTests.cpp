#include "render/features/granular/SurfaceField.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace azurerender;
using namespace azurerender::granular;
namespace {
void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}
float half(std::uint16_t bits) {
    const int exponent = (bits >> 10) & 31;
    check(exponent != 31, "Nonfinite surface sample");
    const float value = std::ldexp(static_cast<float>((bits & 1023) + (exponent ? 1024 : 0)),
                                   exponent ? exponent - 25 : -24);
    return (bits & 32768) ? -value : value;
}

struct Probe {
    test::VulkanComputeFixture& host;
    SurfaceField field;
    FeatureBuffer samples;
    History last;
    scene::GranularSurface settings;
    explicit Probe(test::VulkanComputeFixture& device, const char* shaders)
        : host(device), field(*device.backend, shaders),
          samples(device.allocator, SurfaceField::bytes, true, VK_BUFFER_USAGE_TRANSFER_DST_BIT) {}

    void advance(const SurfaceInput& input, bool readback = true) {
        const auto step = evolve(last, input, settings);
        RenderGraph graph;
        const auto data = field.schedule(graph, step);
        const auto& copy = samples.value();
        VkCommandBuffer command{};
        if (readback) {
            const auto read = graph.addCommandPass("probe", [&](auto& commands) {
                VkBufferCopy region{0, 0, copy.size};
                vkCmdCopyBuffer(command, graph.buffer(data), copy.buffer, 1, &region);
                commands.bufferBarrier({copy.buffer, 0, copy.size, VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
            });
            graph.use(read, data, RenderGraphUsage::TransferSrc, false);
        } else graph.markOutput(data);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        host.submit([&](auto& commands, VkCommandBuffer cmd) {
            command = cmd;
            graph.execute(&commands);
        });
        if (readback) host.allocator.invalidate(copy, 0, copy.size);
        last = step.next;
    }

    std::uint32_t at(int x, int z) const {
        x += resolution / 2 - last.center[0] * cellsPerMeter;
        z += resolution / 2 - last.center[1] * cellsPerMeter;
        check(x >= 0 && x < resolution && z >= 0 && z < resolution, "Probe outside window");
        return static_cast<const std::uint32_t*>(samples.value().mapped)[x + z * resolution];
    }
    float height(int x, int z) const { return half(static_cast<std::uint16_t>(at(x, z))); }
    float compact(int x, int z) const { return half(static_cast<std::uint16_t>(at(x, z) >> 16)); }
    bool empty() const {
        const auto* cells = static_cast<const std::uint32_t*>(samples.value().mapped);
        for (int i = 0; i != resolution * resolution; ++i)
            if (cells[i]) return false;
        return true;
    }
};

void checkRecoveryRate(Probe& p) {
    std::vector<std::uint32_t> reference(resolution * resolution);
    for (int rate : {120, 60, 30}) {
        SurfaceInput input;
        input.contacts.grounded = true;
        input.contacts.soles[0] = {{-.13F,0,-.1F}, {-.13F,0,.1F}, true};
        p.advance(input, false);
        for (int i = 1; i <= rate; ++i) {
            input.seconds = double(i) / rate;
            if (i == rate / 2) input.contacts.soles = {};
            p.advance(input, i == rate);
        }
        check(p.height(-6,0) < -.01F, "Missing mark in pacing check");
        const auto* mapped = p.samples.value().mapped;
        if (rate == 120) std::memcpy(reference.data(), mapped, SurfaceField::bytes);
        else check(std::memcmp(reference.data(), mapped, SurfaceField::bytes) == 0,
                   "Changing presentation rate changed the settled field");
    }
    std::cout << "Identical recovery at 30, 60 and 120 presentations/s across "
              << reference.size() << " packed cells\n";
}

void checkFootfall(Probe& p) {
    SurfaceInput input;
    input.contacts.grounded = true;
    input.contacts.speed = 2.2F;
    auto& shoe = input.contacts.soles[0];
    shoe = {{-.13F,0,-.1F}, {-.13F,0,.1F}, true};
    const auto defaults = p.settings;
    p.settings.depth = .045F;
    p.settings.recoverySeconds = 4.F;
    p.settings.smoothing = .0016F;
    auto measure = [&](int tick) {
        input.seconds = double(tick) / stepsPerSecond;
        p.advance(input);
        const float heel = -p.height(-6,-4), toe = -p.height(-6,4);
        const float compact = p.compact(-6,-4), bank = p.height(-11,-4);
        std::cout << "Pressure tick " << tick << " heel " << heel << " toe " << toe
                  << " compact " << compact << " rim " << bank << '\n';
        return Vec4{heel, toe, compact, bank};
    };
    const auto first = measure(0);
    check(first[0] > 0 && first[0] < .002F && first[1] == 0 && first[2] < .05F &&
          first[3] < .0001F, "Full footprint at first contact");
    const auto roll = measure(7);
    check(roll[0] > .012F && roll[0] < .032F && roll[1] < .002F &&
          roll[2] > first[2] && roll[2] < .95F && roll[3] > first[3], "Missing heel lead");
    const auto transfer = measure(13);
    check(transfer[0] > roll[0] && transfer[1] > .006F && transfer[1] < transfer[0] * .7F,
          "Pressure did not roll onto the toe");
    const auto peak = measure(24);
    check(peak[0] > .03F && peak[1] > .03F && peak[2] > .9F && peak[3] > roll[3],
          "Incomplete weight transfer or bank");
    const auto held = measure(48);
    check(std::abs(peak[0] - held[0]) < .0005F, "Holding a stance kept excavating");
    shoe.down = false;
    // Publish lift on the next tick, before batching the unoccupied bed.
    input.seconds = 49. / stepsPerSecond;
    p.advance(input, false);
    Vec4 previous = held;
    for (int seconds : {1, 3, 6, 10, 15, 34}) {
        const int tick = 48 + seconds * stepsPerSecond;
        while (p.last.tick + 30 < tick) {
            input.seconds = double(p.last.tick + 30) / stepsPerSecond;
            p.advance(input, false);
        }
        const auto after = measure(tick);
        if (seconds == 34) {
            check(p.empty(), "FP16 residue after recovery");
            break;
        }
        check(after[0] < previous[0] && after[1] < previous[1] && after[2] < previous[2] &&
              after[3] < previous[3], "Sand failed to settle after release");
        if (seconds == 1) check(after[0] > .014F && after[2] > .38F, "Trail vanished abruptly");
        previous = after;
    }
    check(previous[0] < .0006F && previous[1] < .0006F && previous[2] < .015F &&
          previous[3] < .0003F, "Visible footprint residue");
    p.settings = defaults;
}

void checkSoleTracks(Probe& p) {
    SurfaceInput in;
    in.contacts.grounded = in.contacts.motion.sliding = true;
    in.contacts.speed = 5;
    p.advance(in, false);
    for (int i = 1; i <= 60; ++i) {
        in.seconds = i / 60.;
        const float z = -i / 12.F;
        in.position = {0, z};
        in.contacts.soles[0] = {{-.16F,0,z+.1F}, {-.16F,0,z-.1F}, i < 21 || i > 33};
        in.contacts.soles[1] = {{.12F,0,z+.20F}, {.20F,0,z}, true};
        p.advance(in, i == 60);
    }
    float low = 1, high = -1;
    for (int i = 39; i < 177; ++i) {
        check(p.height(6,-i) < -.014F && p.compact(6,-i) > .45F, "Lost loaded shoe");
        float peak = 0;
        for (int x = 11; x <= 22; ++x) peak = std::max(peak, p.height(x,-i));
        low = std::min(low,peak);
        high = std::max(high,peak);
    }
    check(high > .016F && high-low > .006F, "Side bank lacks local variation");
    check(p.height(-7,-52) < -.015F && p.height(-7,-148) < -.015F &&
          std::abs(p.height(-7,-90)) < .001F, "A raised foot must leave a gap");
    std::cout << "Swept shoe, independent gap and bank range (m) " << low << " " << high << '\n';
}

void simulate(test::VulkanComputeFixture& gpu, const char* shaders) {
    Probe p(gpu, shaders);
    checkRecoveryRate(p);
    checkFootfall(p);
    checkSoleTracks(p);
    SurfaceInput in;
    auto& contact = in.contacts;
    contact.grounded = true;
    contact.soles[0] = {{-.13F,0,-.1F}, {-.13F,0,.1F}, true};
    contact.soles[1] = {{.13F,0,-.1F}, {.13F,0,.1F}, true};
    p.advance(in, false);
    in.seconds = .2;
    p.advance(in);
    const auto fresh = p.height(-6,0);
    check(fresh < -.027F && p.height(5,0) < -.027F && p.compact(-6,0) > .75F, "Missing dual imprint");
    check(p.height(0,0) > 0 && p.height(18,0) == 0, "Shoe bank and exterior");
    const auto raw = p.at(-6,0);
    p.advance(in);
    check(p.at(-6,0) == raw, "Paused field changed");
    contact.soles = {};
    in.position = {2.72F, -2.65F};
    in.seconds = 25. / 120;
    p.advance(in);
    check(p.last.center == Tile{3,-3} && p.height(-6,0) < -.026F, "Shift moved the footprint");
    check(p.at(482, -480) == 0, "New border not clear");
    const auto shifted = p.at(-6,0);
    in.position = {};
    in.seconds = 0;
    contact.soles[0] = {{-.13F,0,-.1F}, {-.13F,0,.1F}, true};
    contact.soles[1] = {{.13F,0,-.1F}, {.13F,0,.1F}, true};
    p.advance(in, false);
    in.seconds = .2;
    p.advance(in);
    in.seconds = 25. / 120;
    contact.soles = {};
    p.advance(in);
    check(shifted == p.at(-6,0), "Integer scroll changed FP16 channels");
    for (int i = 1; i <= 20; ++i) {
        in.seconds = (25 + 30 * i) / 120.;
        p.advance(in, i == 20);
    }
    const auto restored = p.height(-6,0);
    check(restored < -.002F && restored > fresh * .6F && p.compact(-6,0) < .6F, "Five-second recovery");
    std::cout << "Fresh and recovered depths (m) " << fresh << " " << restored << '\n';

    in.seconds = 0;
    p.advance(in);
    contact.motion.sliding = true;
    contact.speed = 5;
    for (int i = 1; i <= 40; ++i) {
        in.seconds = i / 60.;
        in.position[1] = -i / 12.F;
        p.advance(in, i == 40);
    }
    for (int i = 6; i < 123; ++i) {
        check(p.height(0,-i) < -.046F && p.compact(0,-i) > .86F, "Discontinuous groove");
        check(p.height(-13,-i) > .021F && p.height(12,-i) > .021F, "Missing side banks");
    }
    contact.motion.sliding = false;
    contact.motion.pulseStrength = 1;
    contact.motion.pulseCenter = in.position;
    for (int i = 1; i <= 36; ++i) {
        in.seconds = (40 + i) / 60.;
        contact.motion.pulseAge = i / 60.F;
        p.advance(in, i == 36);
    }
    const auto crest = p.height(117,-134);
    check(crest > .12F && std::abs(p.height(0,-80)) < .001F && p.compact(0,-80) < .001F,
          "Pulse failed to raise crest and flatten wake");
    std::cout << "Continuous groove, crest and wake (m) " << crest << ' ' << p.height(0,-80) << '\n';
    in.position = {21,23};
    contact.motion = {};
    in.seconds += .02;
    p.advance(in);
    check(p.empty(), "Teleport retained a trail");
}
} // namespace

int main(int argc, char** argv) {
    try {
        check(argc == 2, "Expected shader directory");
        test::VulkanComputeFixture gpu(true);
        simulate(gpu, argv[1]);
        gpu.close();
        check(!gpu.errors, "Vulkan validation failed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
