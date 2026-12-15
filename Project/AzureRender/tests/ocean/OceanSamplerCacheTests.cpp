// Standalone process. Allocation tracking is local to this test executable.
#include "render/features/ocean/OceanSurfaceSampler.hpp"

#include <array>
#include <atomic>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace {
thread_local bool sampling = false;
thread_local std::size_t allocations = 0;

using azurerender::OceanSurfaceComponent;
using azurerender::ocean::OceanSurfaceSampler;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

std::array<float, 5> sample(const OceanSurfaceSampler& sampler, float time) {
    return {sampler.sampleHeight(0.F, 0.F, 0.F, time),
            sampler.sampleHeight(0.F, 1.F, 0.F, time),
            sampler.sampleHeight(0.F, -1.F, 0.F, time),
            sampler.sampleHeight(0.F, 0.F, 1.F, time),
            sampler.sampleHeight(0.F, 0.F, -1.F, time)};
}
using Series = std::array<std::array<float, 5>, 128>;

void fillSeries(OceanSurfaceSampler& sampler, Series& output) {
    for (std::size_t i = 0; i < output.size(); ++i)
        output[i] = sample(sampler, static_cast<float>(i / 2) / 60.F);
}

void checkWorkerIsolation() {
    std::array<OceanSurfaceSampler, 2> workers;
    std::array<Series, 2> expected{}, actual{};
    std::array<std::size_t, 2> counts{};
    for (unsigned i = 0; i < workers.size(); ++i) {
        OceanSurfaceComponent settings;
        settings.cascadeCount = i + 3;
        settings.seed += i;
        settings.windDirectionDegrees = i == 0 ? -16.F : 50.F;
        workers[i].configure(settings);
        OceanSurfaceSampler reference;
        reference.configure(settings);
        fillSeries(reference, expected[i]);
    }
    check(expected[0] != expected[1], "Worker inputs must have distinct wave fields");

    std::atomic<unsigned> ready{0};
    const auto sampleWorker = [&](unsigned index) {
        ++ready;
        while (ready.load() != workers.size()) std::this_thread::yield();
        sampling = true;
        fillSeries(workers[index], actual[index]);
        sampling = false;
        counts[index] = allocations;
    };
    std::thread first(sampleWorker, 0U);
    std::thread second(sampleWorker, 1U);
    first.join();
    second.join();
    check(actual == expected, "Parallel samplers diverged from serial references");
    allocations += counts[0] + counts[1];
}
}

void* operator new(std::size_t size) {
    if (sampling) ++allocations;
    if (auto* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc{};
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

int main() {
    OceanSurfaceSampler sampler, other;
    OceanSurfaceComponent settings;
    settings.cascadeCount = 4;
    other.configure(settings);
    const auto unchanged = sample(other, .75F);
    check(sampler.evaluateFftDisplacement(1.F, -2.F, 0.F) == std::array<float, 3>{},
          "Unconfigured sampler must have no FFT displacement");

    for (unsigned count : {1U, 4U, 3U, 2U, 0U, 5U, 4U}) {
        settings.cascadeCount = count;
        ++settings.seed;
        sampler.configure(settings);
        OceanSurfaceSampler reference;
        reference.configure(settings);
        for (float seconds : {0.F, 1.F, 1.F, .25F, 32.F, 0.F}) {
            const auto expected = sample(reference, seconds);
            sampling = true;
            sampler.configure(settings);
            const auto actual = sample(sampler, seconds);
            const auto isolated = sample(other, .75F);
            sampling = false;
            check(actual == expected, "Reconfiguration or time change corrupted a sample");
            check(isolated == unchanged, "A different sampler changed the active instance");
            for (const float height : actual) check(std::isfinite(height), "Nonfinite height");
        }
        auto calm = settings;
        calm.windSpeedMetersPerSecond = 0.F;
        sampler.configure(calm);
        check(sampler.evaluateFftDisplacement(1.F, -2.F, .25F) == std::array<float, 3>{},
              "Calm water kept a stale FFT band");
    }
    checkWorkerIsolation();
    std::printf("Sampling allocations: %zu\n", allocations);
    check(allocations == 0, "Temporary allocation during sampling");
}
