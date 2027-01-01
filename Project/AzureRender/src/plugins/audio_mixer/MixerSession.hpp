#pragma once
#include "MixerDeck.hpp"
#include "editor/plugins/IDirtyDocument.hpp"
#include "editor/commands/EditRegistry.hpp"

namespace azurerender::audio_mixer {
struct LiveVoice {
    std::string node, asset;
    float gain = 0, envelope = 0;
    double cursor = 0;
    bool playing = false, metered = false;
};

struct MixerSession final : IDirtyDocument, std::enable_shared_from_this<MixerSession> {
    explicit MixerSession(EditorContext& owner) : owner_(owner) {}
    bool dirty() const override { return preset.dirty(deck.settings()); }
    void save() override;
    EditorContext& owner_;
    MixerDeck deck;
    PresetFile preset;
    std::vector<LiveVoice> scene;
    bool visible = false, sceneDevice = false;
    std::string error;

    EditRegistry::Restore checkpoint(bool capturePreset = false);
    Json describe() const;
    void tick(EditorSession& session, double delta);
    void observePlay(EditorSession& session);
    void applyToSelection(EditorContext& context, std::size_t bus) const;
    Json addSource(EditorContext& context, const Json& args) const;
    std::size_t routedSources() const;
    void add(const EditorContext& context, const Json& args);
private:
    mutable std::uint64_t routeRevision_ = 0;
    mutable std::size_t routedSources_ = 0;
};
void registerPresets(EditRegistry&, EditorSession&);
}
