#include "app/AzureRenderOptions.hpp"
#include "app/QaProfile.hpp"
#include "app/capture/CaptureManifest.hpp"
#include "app/capture/CaptureMaterials.hpp"
#include "assets/AssetFingerprint.hpp"
#include "assets/GltfLoader.hpp"
#include "assets/StylizedToon.hpp"
#include "assets/ToonEmissionTrack.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/ViewSampling.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"

#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace {
using namespace azurerender;
using namespace azurerender::capture;
using Json = nlohmann::json;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

class Scene final : public ISceneRenderer {
public:
    LoadedAsset data;
    RendererSceneState snapshot;
    std::optional<SceneReferenceDepthCapture> depth;
    Scene() { snapshot.asset = &data; }
    std::string_view name() const noexcept override { return "test"; }
    SceneRendererCapabilities capabilities() const override { return {}; }
    void onLoad(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData&) override {}
    void recordScene(const RenderContext&) override {}
    void onUnload(const RenderContext&) override {}
    const RendererSceneState* sceneState() const noexcept override { return &snapshot; }
    std::optional<SceneReferenceDepthCapture> readReferenceSceneDepth() const override { return depth; }
};

void verify(const std::filesystem::path& fixture) {
    AssetFingerprint key;
    key.append("foo");
    key.append("bar");
    check(key.hex() == "85944171f73967e8" && key.hex() == AssetFingerprint::of("foobar"), "FNV input order");
    AzureRenderOptions options{};
    RenderSettings settings;
    ScreenStatus screen;
    ViewSampling sampling;
    QaProfile qa;
    MainLightShadowLayout shadow;
    Scene scene;
    CaptureView view{settings, settings, qa, screen, sampling, shadow, &scene, {}, {}, 0, false};
    CaptureSession session{options, {}, fixture, fixture, "test", "none", 1, 1};
    CaptureRaster raster{{320, 200}, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT,
                         VK_FORMAT_R8G8B8A8_UNORM, 0, 2, 1};
    const auto read = [&] { return Json::parse(captureManifest(session, view, raster)); };
    check(read().at("materialInventory").empty(), "Unexpected empty-scene inventory");
    auto& asset = scene.data;
    asset.materials.resize(2);
    asset.primitives.resize(3);
    asset.primitives[1].materialIndex = 1;
    auto& m = asset.materials.front();
    m.name = "Textile\n\"A\"";
    m.materialFeatures = 0;
    const auto legacy = read();
    const auto& rows = legacy.at("materialInventory");
    check(legacy.at("qaStateFingerprintVersion") == 4 && rows.size() == 2 && rows.at(0).at("name") == m.name &&
          rows.at(0).at("primitiveCount") == 2 && rows.at(1).at("primitiveCount") == 1, "Legacy inventory");
    check(!CaptureMaterials::collect(&asset).hasToon, "Legacy profile was misidentified");

    m.materialProfileVersion = 2;
    m.materialProfileExplicit = true;
    auto profile = std::make_shared<StylizedToon>();
    m.stylizedToon = profile;
    profile->shadow.color = {.58F, .61F, .74F, 1};
    profile->lightMaxLimit = .8F;
    profile->asUnlit = .15F;
    profile->textures[0] = 4;
    m.textureSettings[2].colorSpace = "linear";
    const auto start = read();
    const auto& row = start.at("materialInventory").at(0).at("stylizedToon");
    const auto& mask = row.at("textures").at("shadowBorderMask");
    check(start.at("qaStateFingerprintVersion") == 5 && row.at("shadowBlur") == 0 &&
          row.at("lightMaxLimit").get<float>() == .8F && row.at("asUnlit").get<float>() == .15F &&
          row.at("shadowColor").get<StylizedToon::Color>() == profile->shadow.color &&
          mask.at("slot") == 2 && mask.at("index") == 4 && mask.at("settings").at("colorSpace") == "linear",
          "Missing toon values");
    const auto baseline = start.at("qaStateHash");
    const auto changed = [&] { return read().at("qaStateHash") != baseline; };
    profile->shadow.blur = .125F;
    check(changed(), "Shadow step not captured");
    profile->shadow.blur = 0;
    profile->lightMaxLimit = .9F;
    check(changed(), "Light limit not captured");
    profile->lightMaxLimit = .8F;
    profile->rimIndirBlur = .4F;
    check(changed(), "Packed lobe not captured");
    profile->rimIndirBlur = 0;
    profile->textures[0] = 7;
    check(changed(), "Different texture in the same slot not captured");
    profile->textures[0] = 4;
    m.textureSettings[2].wrapU = "clamp";
    check(changed(), "Sampler not captured");
    m.textureSettings[2].wrapU = "repeat";
    check(!changed(), "Restoring inputs changed the fingerprint");

    Json track{{"colorSpace", "linear"}, {"loop", true}, {"interpolation", "linear"},
               {"keys", Json::array({Json{{"time", 0}, {"value", {1, 0, 0}}},
                                     Json{{"time", 1}, {"value", {0, 1, 0}}}})}};
    m.emissiveStrength = 1;
    auto bind = [&] {
        profile->emissionColorTrack = std::make_shared<ToonEmissionTrack>(ToonEmissionTrack::read(track, "test"));
        return read().at("qaStateHash").get<std::string>();
    };
    const auto original = bind();
    track["keys"][1]["value"][0] = .25;
    check(original != bind(), "Emission key not captured");
    scene.depth.emplace();
    scene.depth->extent = {1, 1};
    scene.depth->rasterDepth = scene.depth->hardwareDepth = {0};
    scene.depth->objectIds = {1};
    // An incomplete reference must fail before any plane can be published.
    session.output = fixture / "invalid" / "manifest.json";
    try { (void)read(); }
    catch (const std::runtime_error& e) {
        if (std::string(e.what()) == "Invalid scene reference visibility input dimensions") return;
        throw;
    }
    throw std::runtime_error("Accepted incomplete visibility inputs");
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("Expected a read-only capture fixture");
    verify(std::filesystem::u8path(argv[1]));
    std::cout << "Capture inventory, toon input identity and attachment validation passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
