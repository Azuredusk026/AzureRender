#include "scenes/SceneShadowBinding.hpp"
#include "scenes/StaticSnapshotReuse.hpp"
#include <cstdio>
#include <cstdlib>
using namespace azurerender;

namespace {
int checks = 0;
void require(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "failed at line %d\n", line);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(value) require((value), __LINE__)
struct Frame {
    int camera = 0, geometry = 0, light = 0, material = 0, caster = 0;
    int projection = 0, visibility = 0, shadowTarget = 0, output = 0, water = 0, clouds = 0;
    bool skinned = false, transparent = false, history = false;
    bool eligible() const { return !skinned && !transparent && !history; }
    StaticDrawKey key() const {
        StaticDrawKey k;
        k.shadow.add(geometry, caster, projection, shadowTarget);
        k.opaque.add(camera, light, material, visibility, output);
        return k;
    }
};
using Cache = StaticSnapshotReuse<2>;
void verifyEligibility() {
    AssetMaterial m;
    CHECK(staticSnapshotMaterial(m));
    m.materialStencil.enabled = true;
    CHECK(!staticSnapshotMaterial(m));
    m.materialStencil.enabled = false;
    m.materialFeatures |= MaterialFeatureSceneRefraction;
    CHECK(!staticSnapshotMaterial(m));
    m.materialFeatures = MaterialFeatureNeutralFallback;
    m.unlitTextureLayers.present = true;
    CHECK(!staticSnapshotMaterial(m));
    m.unlitTextureLayers.present = false;
    m.coverageTexture.present = true;
    CHECK(!staticSnapshotMaterial(m));
    m.coverageTexture.present = false;
    m.alphaMode = AssetAlphaMode::Mask;
    CHECK(!staticSnapshotMaterial(m));
    m.alphaMode = AssetAlphaMode::Blend;
    CHECK(!staticSnapshotMaterial(m));
    m.alphaMode = AssetAlphaMode::Opaque;
    m.nprDiffuse.screenLightingNormal = true;
    CHECK(!staticSnapshotMaterial(m));
    m.nprDiffuse.screenLightingNormal = false;
    m.outlineSurface.present = true;
    CHECK(!staticSnapshotMaterial(m));
    LoadedAsset mesh;
    CHECK(staticSnapshotGeometry(mesh));
    mesh.hasSkin = true;
    CHECK(!staticSnapshotGeometry(mesh));
    mesh.hasSkin = false;
    mesh.animations.emplace_back();
    CHECK(!staticSnapshotGeometry(mesh));
    mesh.animations.clear();
    mesh.morphTargetCount = 1;
    CHECK(!staticSnapshotGeometry(mesh));
    mesh.morphTargetCount = 0;
    mesh.morphRanges.emplace_back();
    CHECK(!staticSnapshotGeometry(mesh));
}


void verifyChanges() {
    for (int Frame::*field : {&Frame::camera, &Frame::geometry, &Frame::light, &Frame::material,
                              &Frame::caster, &Frame::projection, &Frame::visibility,
                              &Frame::shadowTarget, &Frame::output, &Frame::water, &Frame::clouds}) {
        Cache c;
        Frame f;
        auto first = c.prepare(0, 0, f.key());
        CHECK(!first.opaque && !first.shadow);
        c.submit(1);
        ++(f.*field);
        auto next = c.prepare(0, 1, f.key());
        CHECK(next.opaque == (field == &Frame::water || field == &Frame::clouds));
        CHECK(next.shadow == (field != &Frame::caster && field != &Frame::geometry &&
                              field != &Frame::projection && field != &Frame::shadowTarget));
    }
    for (bool Frame::*field : {&Frame::skinned, &Frame::transparent, &Frame::history}) {
        Cache c;
        Frame f;
        c.prepare(0, 0, f.key());
        c.submit(1);
        f.*field = true;
        CHECK(!f.eligible());
        c.invalidate();
        c.submit(2);
        auto next = c.prepare(0, 2, f.key());
        CHECK(!next.opaque && !next.shadow);
    }
}
void verifyLifecycle() {
    Cache c;
    Frame f;
    c.prepare(0, 0, f.key());
    c.submit(1);
    auto b = c.prepare(1, 1, f.key());
    CHECK(!b.opaque && b.shadow);
    c.submit(2);
    auto a = c.prepare(0, 2, f.key());
    CHECK(a.opaque && a.shadow);
    c.submit(3);
    CHECK(c.prepare(1, 3, f.key()).opaque);
    c.abandon();
    CHECK(!c.prepare(1, 3, f.key()).opaque);
    c.submit(4);
    CHECK(!c.prepare(0, 0, f.key()).shadow);
    c.submit(5);
    CHECK(!c.prepare(0, 4, f.key()).shadow);
    c.submit(6);
    c.invalidate();
    CHECK(!c.prepare(0, 6, f.key()).opaque);
    c.submit(7);
    c.prepare(0, 7, f.key());
    CHECK(!c.prepare(0, 7, f.key()).opaque);
    c.submit(7);
    CHECK(!c.prepare(0, 7, f.key()).opaque);
    c.submit(8);
    CHECK(!c.prepare(2, 8, f.key()).opaque);
    c.submit(9);
    CHECK(!c.prepare(0, 9, f.key()).opaque);
    c.submit(10);
    c.submit(11);
    CHECK(!c.prepare(0, 11, f.key()).opaque);
}
void verifyMotion() {
    Cache c;
    Frame f;
    for (unsigned i=0; i<600; ++i) {
        f.camera = i < 100 ? 0 : (i < 300 ? int(i) : 300);
        f.projection = f.camera / 4;
        ++f.water;
        ++f.clouds;
        auto h = c.prepare(i%2, i, f.key());
        CHECK(h.opaque == ((i >= 2 && i < 100) || i >= 302));
        CHECK(h.shadow == (i != 0 && !(i >= 100 && i <= 300 && i%4 == 0)));
        c.submit(i+1);
    }
    CHECK(c.opaqueHits() == 396);
}
void verifyScratch() {
    Cache c;
    for (unsigned i = 0; i < 30; ++i) {
        auto key = c.begin();
        if (i >= 3) CHECK(key.opaque.capacity() >= sizeof(float) * 200);
        key.opaque.add(std::array<float,200>{});
        auto hits = c.prepare(i % 2, i, std::move(key));
        CHECK(hits.opaque == (i >= 2));
        c.submit(i + 1);
    }
}
void verifyExactKeys() {
    StaticDrawKey x, y;
    x.opaque.add(0.F);
    y.opaque.add(-0.F);
    CHECK(!(x.opaque == y.opaque));
    StaticDrawKey a,b;
    a.shadow.sequence(std::vector<int>{1});
    a.shadow.sequence(std::vector<int>{2,3});
    b.shadow.sequence(std::vector<int>{1,2});
    b.shadow.sequence(std::vector<int>{3});
    CHECK(!(a.shadow == b.shadow));
}
}
void verifyShadowBinding() {
    RenderContext context{};
    const SceneShadowBinding loaded{context.shadowImageView, context.shadowSampler, 1024, 2};
    context.shadowCascadeCount = 2;
    context.shadowMapSize = 2048;
    const auto rejected = [&] {
        CHECK(!loaded.matches(context));
        bool failed = false;
        try { loaded.requireCompatible(context); }
        catch (const std::invalid_argument&) { failed = true; }
        CHECK(failed);
    };
    loaded.requireCompatible(context);
    for (auto count : {0u, 4u}) { context.shadowCascadeCount = count; rejected(); }
    context.shadowCascadeCount = 2;
    context.shadowMapSize = 4096;
    rejected();
    context.shadowMapSize = 2048;
    context.shadowImageView = reinterpret_cast<VkImageView>(std::uintptr_t{1});
    rejected();
    context.shadowImageView = VK_NULL_HANDLE;
    context.shadowSampler = reinterpret_cast<VkSampler>(std::uintptr_t{1});
    rejected();
    context.shadowSampler = VK_NULL_HANDLE;
    CHECK(loaded.matches(context));
}
int main() {
    verifyShadowBinding();
    verifyEligibility();
    verifyChanges();
    verifyLifecycle();
    verifyScratch();
    verifyMotion();
    verifyExactKeys();
    std::printf("snapshot checks=%d motionFrames=600 opaqueHits=396\n",checks);
}
