#include "EmitterPreview.hpp"
#include "editor/EditorContext.hpp"
#include "editor/commands/EditContracts.hpp"
#include "scene/ParticleSampling.hpp"
#include "scene/RenderComponentSet.hpp"

namespace azurerender::vfx_editor {
const Emitter* emitter(const SceneNode* node) {
    return node && node->renderComponents ? node->renderComponents->get<Emitter>() : nullptr;
}

void Preview::transport(const EditorContext& c, const std::string& action, double seconds) {
    const auto* node = c.selectedNode();
    if (action == "release") {
        target_.clear();
        seconds_ = 0.;
        running_ = false;
    } else {
        if (!available_) throw EditRejection("当前工程的场景预览由其他插件提供。");
        if (!emitter(node)) throw EditRejection("请选择粒子发射器。");
        if (action!="play" && action!="pause" && action!="step" && action!="reset" && action!="seek")
            throw EditRejection("未知的粒子预览操作。");
        if (action=="step" && (seconds<=0 || seconds>1)) throw EditRejection("单步间隔须大于零且不超过一秒。");
        if (node->id != target_) seconds_ = 0.;
        target_ = node->id;
        running_ = action=="play";
        if (action=="reset") seconds_ = 0.;
        if (action=="seek") seconds_ = seconds;
        if (action=="step") seconds_ = std::min(86400.,seconds_+seconds);
    }
    frame_.reset();
}

void Preview::tick(const EditorContext& c, double delta) {
    if (!active()) return;
    const auto* node = c.selectedNode();
    if (!emitter(node) || node->id!=target_) {
        transport(c,"release",0);
    } else if (running_) {
        seconds_ = std::min(86400.,seconds_+std::clamp(delta,0.,.25));
        if (seconds_>=86400.) running_ = false;
        frame_.reset();
    }
}

SceneViewSample Preview::sample(const EditorContext& c) const {
    const auto* node = c.selectedNode();
    const auto* selected = emitter(node);
    if (!active() || !selected || node->id!=target_) return {};
    if (frame_ && revision_ == c.revision()) return {frame_,{}};
    const auto& root = selected->birthSource.empty() ? target_ : selected->birthSource;
    auto scene = std::make_shared<SceneDocument>(c.scene());
    for (auto& item : scene->nodes) {
        const auto* source = emitter(&item);
        if (!source || (item.id!=root && source->birthSource!=root)) continue;
        auto components = std::make_shared<scene::RenderComponentSet>(*item.renderComponents);
        auto& preview = std::any_cast<Emitter&>(components->values.at(Emitter::kTypeId));
        preview.clockNode.clear();
        if (item.id==root) {
            // Native birth time = clock * speed - delay. Freeze only the root
            // in this immutable render sample. Children follow its age.
            preview.delay = float(preview.delay-seconds_*preview.speed);
            preview.speed = 0;
        }
        item.renderComponents = std::move(components);
    }
    frame_ = std::move(scene);
    revision_ = c.revision();
    return {frame_,{}};
}

Json Preview::describe(const EditorContext& c, bool details) {
    Json out{{"available",available_},{"target",target_},{"playing",running_},{"seconds",seconds_}};
    const auto* node = c.selectedNode();
    const auto* e = emitter(node);
    if (!e) return out;
    out["node"] = node->id;
    out["shape"] = internal::vectorLength(e->direction) < 1.e-6F ? "sphere" : "box";
    if (!details) return out;
    out["fields"] = c.componentData(node->id,Emitter::kTypeId);
    const auto& pool = cache.inspect(c,*node);
    const auto capacity = unsigned(pool.roots/e->atlasFrames);
    out["capacity"] = capacity;
    if (pool.recipe) out["pool"] = pool.recipe->encode();
    if (node->id == target_ && e->birthSource.empty()) {
        const auto snapshot = sample(c);
        const auto& frozen = *emitter(&snapshot.scene->nodes[c.selectedNodeIndex()]);
        unsigned live = 0;
        for (unsigned i=0; i<capacity; ++i)
            if (const auto birth = scene::particles::birth(frozen,0,i,capacity,2)) {
                if (!live) out["firstFrame"] = scene::particles::atlasFrame(frozen,*birth);
                ++live;
            }
        out["liveFullDetail"] = live;
    }
    return out;
}
}
