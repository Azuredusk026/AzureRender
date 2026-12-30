#include "plugins/narrative/preview/StorySequencePreview.hpp"

#include "plugins/narrative/document/StoryTimeline.hpp"
#include "plugins/narrative/stages/LayeredStory.hpp"
#include "LayeredSequencePreview.hpp"
#include "SceneStagePreview.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;
} // namespace

void StorySequencePreview::load(std::shared_ptr<const Layered2DScene> scene, Json value,
                                  story::StoryDocument::Catalog catalog) {
    if (!scene) throw std::invalid_argument("Expected a layered sequence");
    auto document = std::make_shared<const story::StoryDocument>(std::move(value), story::layeredStory(scene), std::move(catalog));
    *this = {};
    scene_ = std::move(scene);
    story_ = std::move(document);
}

void StorySequencePreview::loadProgram(std::shared_ptr<const Layered2DScene> scene,Json value,
                                         story::StoryDocument::Catalog catalog,story::StoryStage projection) {
    auto doc = std::make_shared<const story::StoryDocument>(std::move(value),projection,std::move(catalog));
    if (!doc->projection().program()) throw std::invalid_argument("Missing stage program");
    *this = {};
    programProjection_=std::move(projection);
    story_ = std::move(doc);
    scene_ = std::move(scene);
}

void StorySequencePreview::bind(std::shared_ptr<narrative::IStageView> view) {
    if (!view || !story_ || !story_->projection().program()) throw std::invalid_argument("Expected a stage program");
    narrative::validateStage(*story_->projection().program(),view->adapter());
    view_ = std::move(view);
}

void StorySequencePreview::reload(Json value) {
    reload(std::move(value),cursor_);
}

void StorySequencePreview::reload(Json value,const Cursor& position) {
    if (!story_) throw std::invalid_argument("No sequence is bound");
    // Validate the replacement and resample the active branch off to the side.
    // A rejected drag must leave the last good frame and its cursor intact.
    StorySequencePreview next;
    if (view_) {
        next.loadProgram(scene_,std::move(value),story_->catalog(),programProjection_);
        next.bind(view_);
    } else next.load(scene_, std::move(value), story_->catalog());
    next.resample(position);
    *this = std::move(next);
}

void StorySequencePreview::resample(const Cursor& saved) {
    if (!story_ || saved.id.empty() || !story_->contains(saved.id)) return;
    auto next = saved;
    if (!next.origin.empty() && !story_->contains(next.origin)) {
        next.origin.clear();
        next.originTime = -1;
    }
    seek(next);
}

void StorySequencePreview::seek(const Cursor& position) {
    if (position.id.empty()) { cursor_ = {}; frame_.reset(); sceneFrame_ = {}; camera_.clear(); return; }
    if (!story_) throw std::invalid_argument("No sequence is bound");
    if (const auto* program=story_->projection().program()) {
        if (!view_) throw std::logic_error("No preview stage is bound");
        narrative::Cursor cursor;
        cursor.position = program->entry(position.id);
        cursor.seconds = position.seconds;
        auto frame = view_->capture(narrative::sampleStage(*program,cursor),*story_);
        cursor_ = position;
        frame_ = std::move(frame.layers);
        sceneFrame_ = std::move(frame.view);
        camera_ = std::move(frame.camera);
        return;
    }
    auto next = narrative::sampleLayeredPreview(*story_,*scene_,position);
    cursor_ = position;
    frame_ = std::move(next);
}

const std::vector<StorySequencePreview::Node>& StorySequencePreview::nodes() const {
    static const std::vector<Node> empty;
    return story_ ? story_->nodes() : empty;
}

bool StorySequencePreview::layeredTools() const {
    return scene_ && story_ && story::hasLayeredTracks(story_->projection());
}

Json StorySequencePreview::describe() const {
    auto list = Json::array();
    for (const auto& node : nodes()) {
        Json entry = {{"id", node.id}, {"duration", node.duration}};
        if (!node.chapter.empty()) {
            entry["chapter"] = node.chapter;
            entry["fragment"] = node.fragment;
            entry["speaker"] = story_->speaker(story_->node(node.id));
        }
        const auto& authored = story_->node(node.id);
        entry["cues"] = authored.value("cues",Json::array());
        if (layeredTools()) {
            entry["transitionEffect"] = authored.value("transitionEffect", Json::object());
            entry["tracks"] = authored.value("tracks", Json::array());
            entry["audio"] = authored.value("audio", Json::array());
        }
        list.push_back(std::move(entry));
    }
    Json current = Json::object();
    if (story_ && !cursor_.id.empty() && story_->contains(cursor_.id)) {
        current["id"] = cursor_.id;
        if (view_) {
            current["camera"] = camera_;
            current["actions"] = story::stageActions(*story_->projection().program(),cursor_.id,cursor_.seconds);
        }
        if (layeredTools()) {
            current["audio"] = story::activeCues(story_->node(cursor_.id), cursor_.seconds);
            current["transitionEffect"] = story_->node(cursor_.id).value("transitionEffect", Json::object());
            current["preview"] = {{"origin", cursor_.origin}, {"originTime", cursor_.originTime},
                                  {"mode", cursor_.mode}, {"rule", cursor_.rule},
                                  {"mesh", cursor_.mesh}, {"particles", cursor_.particles}};
        }
    }
    return {{"nodes", std::move(list)}, {"node", cursor_.id}, {"seconds", cursor_.seconds},
            {"current", std::move(current)}, {"error", error_}};
}
} // namespace azurerender
