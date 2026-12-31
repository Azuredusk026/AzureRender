#pragma once
#include "MixerDeck.hpp"
#include "editor/commands/EditRegistry.hpp"

namespace azurerender::audio_mixer {
struct LiveVoice {
    std::string node, asset;
    float gain = 0, envelope = 0;
    double cursor = 0;
    bool playing = false, metered = false;
};

struct MixerSession final : std::enable_shared_from_this<MixerSession> {
    MixerDeck deck;
    PresetFile preset;
    std::vector<LiveVoice> scene;
    bool visible = false, sceneDevice = false;
    std::string error;

    EditRegistry::Restore checkpoint();
    Json describe() const;
    void tick(EditorSession& session, double delta);
    void observePlay(EditorSession& session);
    void applyToSelection(EditorContext& context, std::size_t bus) const;
    void add(const EditorContext& context, const Json& args);
};
}
