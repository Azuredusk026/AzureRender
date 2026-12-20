#include "support/Check.hpp"
#include "runtime/ScreenEffects.hpp"
#include "runtime/AssetDatabase.hpp"
#include "ecs/World.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {

using namespace azurerender;
namespace fs = std::filesystem;

void checkSelection() {
    ecs::World world;
    ScreenEffectResolver resolver;
    const auto first = world.createEntity();
    const auto second = world.createEntity();
    const auto third = world.createEntity();
    game::ScreenBlackout blackout;
    blackout.ratio = .4F;
    world.addComponent(first, blackout);
    blackout.ratio = .8F;
    blackout.ramp = "first max";
    world.addComponent(second, blackout);
    blackout.ramp = "tie";
    world.addComponent(third, blackout);
    world.addComponent(first, game::ScreenChromatic{});
    game::ScreenMove movement;
    movement.ratio = .2F;
    world.addComponent(second, movement);
    game::ScreenGlitch glitch;
    glitch.cameraActive = true;
    world.addComponent(first, glitch);
    world.addComponent(first, game::ScreenFrameHold{false});
    world.addComponent(second, game::ScreenFrameHold{true});
    world.addComponent(first, game::ScreenNoise{.3F, 0.F, "unused"});
    world.addComponent(second, game::ScreenNoise{.6F, .9F, ""});

    const auto effects = resolver.resolve(&world, nullptr, 0);
    AZURE_TEST_CHECK(effects.blackout && effects.blackout->ramp == "first max");
    AZURE_TEST_CHECK(!effects.chromatic && effects.move && effects.move->ratio == .2F);
    AZURE_TEST_CHECK(effects.glitch && effects.glitch->cameraActive && effects.glitch->ratio == 0);
    AZURE_TEST_CHECK(effects.frameHold && effects.noiseOpacity == .6F);

    glitch.ratio = .5F;
    glitch.cameraActive = false;
    world.addComponent(second, glitch);
    const auto stronger = resolver.resolve(&world, nullptr, 0);
    AZURE_TEST_CHECK(stronger.glitch && !stronger.glitch->cameraActive && stronger.glitch->ratio == .5F);
    const auto disabled = resolver.resolve(nullptr, nullptr, 0);
    AZURE_TEST_CHECK(!disabled.blackout && !disabled.chromatic && !disabled.move && !disabled.glitch);
    AZURE_TEST_CHECK(!disabled.frameHold && disabled.noiseOpacity == 0);
}

struct Fixture {
    const fs::path parent = fs::canonical(fs::temp_directory_path());
    const fs::path directory =
        parent /
        ("azure-screen-effects-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { AZURE_TEST_CHECK(fs::create_directory(directory)); }
    ~Fixture() {
        std::error_code error;
        if (fs::weakly_canonical(directory, error).parent_path() == parent && !error)
            fs::remove_all(directory, error);
    }
};

void writeCurve(const fs::path& path, unsigned width, bool whiteFirst) {
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "P6\n" << width << " 1\n255\n";
    for (unsigned i = 0; i < width; ++i)
        out.write(whiteFirst && !i ? "\xff\xff\xff" : "\0\0\0", 3);
    out.close();
}

void checkNoise() {
    Fixture fixture;
    const auto path = fixture.directory / "noise.ppm";
    Project project;
    project.file = fixture.directory / "screen.azureproject";
    project.mounts["assets"] = fixture.directory;
    AssetDatabase assets(project);
    writeCurve(path, 64, true);
    assets.refresh(true);

    ecs::World world;
    const auto node = world.createEntity();
    world.addComponent(node, game::ScreenNoise{.8F, .75F, "assets:/noise.ppm"});
    ScreenEffectResolver resolver;
    bool rejected = false;
    try {
        (void)resolver.resolve(&world, nullptr, 0);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    auto sample = [&](float seconds) { return resolver.resolve(&world, &assets, seconds).noiseOpacity; };
    rejected = false;
    try {
        (void)sample(std::numeric_limits<float>::infinity());
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    // A ten-second loop samples a half-texel blend at the wrap boundary.
    AZURE_TEST_CHECK(std::abs(sample(0) - .5F) < 1e-5F);
    AZURE_TEST_CHECK(std::abs(sample(10) - .5F) < 1e-5F);
    AZURE_TEST_CHECK(std::abs(sample(5.F / 64) - .2F) < 1e-5F);
    AZURE_TEST_CHECK(std::abs(sample(-5.F / 64) - .8F) < 1e-5F);
    world.addComponent(world.createEntity(), game::ScreenNoise{.4F, 0, ""});
    AZURE_TEST_CHECK(sample(5.F / 64) == .4F);

    writeCurve(path, 64, false);
    assets.refresh(true);
    AZURE_TEST_CHECK(sample(5.F / 64) == .8F);
    writeCurve(path, 32, true);
    assets.refresh(true);
    rejected = false;
    try {
        (void)sample(0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    AZURE_TEST_CHECK(rejected);
    writeCurve(path, 64, true);
    assets.refresh(true);
    AZURE_TEST_CHECK(sample(5.F / 64) == .4F);
}

} // namespace

int main() try {
    checkSelection();
    checkNoise();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
