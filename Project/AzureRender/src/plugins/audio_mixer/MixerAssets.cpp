#include "MixerSession.hpp"
#include "editor/EditorSession.hpp"
#include "editor/shell/AssetCreation.hpp"

namespace azurerender::audio_mixer {
namespace {
std::string defaultPath(const EditorContext& context) {
    if (!context.isProject() || context.project().mounts.empty())
        throw EditRejection("Open a project to save an Audio Mixer Preset.");
    const auto& mounts = context.project().mounts;
    const auto folder = (mounts.count("assets") ? std::string("assets") : mounts.begin()->first) + ":/";
    return asset_creation::nextPath(context.project(), folder, "Mix", ".azuremix");
}

std::string presetPath(const EditorContext& context, const Json& args) {
    if (args.contains("path") == args.contains("asset"))
        throw EditRejection("Choose one Audio Mixer Preset.");
    if (args.contains("path")) return args.at("path");
    const auto id = args.at("asset").get<std::string>();
    const auto& records = context.assets().records();
    const auto found = records.find(id);
    if (found == records.end()) throw EditRejection("The preset is no longer in the Project.");
    return found->second.virtualPath;
}
} // namespace

void MixerSession::save() {
    preset.save(owner_, preset.name().empty() ? defaultPath(owner_) : preset.name(), deck.settings());
}

void registerPresets(EditRegistry& registry, EditorSession& session) {
    using editor_commands::schema;
    const editor_commands::ParameterTypes type;
    const auto state = [&session]() -> MixerSession& { return session.documentService<MixerSession>(); };
    registry.add({"mixer.create", 1, schema({{"destination", type.text}}, {"destination"}), false, false, true},
        [&session](EditorContext& context, const Json& args) {
            const auto path = args.at("destination").get<std::string>();
            if (const auto* reason = asset_creation::unavailable(session, path.substr(0, path.rfind('/') + 1)))
                throw EditRejection(reason);
            session.contentDirectories().cancelRefresh();
            PresetFile file;
            file.save(context, path, {});
            return Json{{"asset", context.assets().idForPath(path)}};
        });
    registry.addSession({"mixer.load", 1, schema({{"path", type.text}, {"asset", type.text}}), false, false, true},
        [state](EditorContext& context, const Json& args) {
            auto& mixer = state();
            if (!context.isProject()) throw EditRejection("Open a project to load a preset.");
            const auto path = presetPath(context, args);
            // Asset activation may simply be a request to focus the current
            // editor. Reload is an explicit action on the bound file.
            if (args.contains("asset") && mixer.dirty()) {
                if (path == mixer.preset.name()) return mixer.describe();
                throw EditRejection("Save the current mix before opening another preset.");
            }
            const auto mix = mixer.preset.load(context.project(), path);
            mixer.deck.listen(false, false);
            mixer.deck.set(mix);
            return mixer.describe();
        }, [state] { return state().checkpoint(true); }, {false, false, {}, false, "audio-mixer"});
    registry.add({"mixer.save", 1, schema({{"path", type.text}, {"copy", type.boolean}}), false, false, true},
        [state, &session](EditorContext& context, const Json& args) {
            auto& mixer = state();
            if (args.contains("path") && args.value("copy", false)) throw EditRejection("Choose one destination.");
            session.contentDirectories().cancelRefresh();
            if (args.contains("path")) mixer.preset.save(context, args.at("path"), mixer.deck.settings());
            else if (args.value("copy", false)) mixer.preset.save(context, defaultPath(context), mixer.deck.settings());
            else mixer.save();
            session.edits().endContinuousEdit();
            return mixer.describe();
        });
}
} // namespace azurerender::audio_mixer
