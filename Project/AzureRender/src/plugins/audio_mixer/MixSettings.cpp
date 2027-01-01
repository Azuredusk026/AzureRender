#include "MixSettings.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include <algorithm>

namespace azurerender::audio_mixer {
namespace {
Json fields() {
    const Json frequency{{"type","integer"},{"minimum",0},{"maximum",20000}};
    return {{"gain",{{"type","number"},{"minimum",0},{"maximum",1}}},
            {"pitch",{{"type","number"},{"minimum",.25},{"maximum",4}}},
            {"lowPassHz",frequency},{"highPassHz",frequency},
            {"muted",{{"type","boolean"}}},{"solo",{{"type","boolean"}}}};
}

Channel read(const Json& values, const Channel& base) {
    return {values.value("gain",base.gain), values.value("pitch",base.pitch),
            values.value("lowPassHz",base.lowPassHz), values.value("highPassHz",base.highPassHz),
            values.value("muted",base.muted)};
}
}

std::size_t busIndex(const std::string& name, bool allowMaster) {
    const auto found = std::find(buses.begin() + (allowMaster ? 0 : 1),buses.end(),name);
    if (found == buses.end()) throw EditRejection("Choose a valid mixer bus.");
    return static_cast<std::size_t>(found-buses.begin());
}

Json controlSchema() {
    auto properties = fields();
    properties["bus"] = {{"type","string"},{"maxLength",32}};
    return editor_commands::schema(properties,{"bus"});
}

MixSettings MixSettings::changed(const Json& patch) const {
    const auto index = busIndex(patch.at("bus"),true);
    if (!index && patch.contains("solo")) throw EditRejection("Solo is unavailable on Master.");
    const bool isolate = patch.value("solo",false);
    if (isolate && patch.value("muted",false)) throw EditRejection("Mute and Solo cannot be enabled on the same bus.");
    MixSettings next = *this;
    auto& channel = next.channels[index];
    channel = read(patch,channel);
    if (isolate) {
        channel.muted = false;
        next.solo = index;
    } else if (index == solo && (patch.contains("solo") || channel.muted)) next.solo = 0;
    if (encode() == next.encode()) throw EditRejection("The bus settings are unchanged.");
    return next;
}

game::AudioMix MixSettings::output(std::size_t bus, bool includeSolo) const {
    const auto& master = channels.front();
    const auto& source = channels.at(bus);
    const auto low = master.lowPassHz && source.lowPassHz ?
        std::min(master.lowPassHz,source.lowPassHz) : std::max(master.lowPassHz,source.lowPassHz);
    return {master.gain, source.gain, master.muted || source.muted || (includeSolo && solo && bus != solo),
            std::clamp(master.pitch*source.pitch,.25F,4.F), low,
            std::max(master.highPassHz,source.highPassHz),true};
}

Json MixSettings::encode() const {
    Json output{{"schemaVersion",1},{"buses",Json::object()}};
    for (std::size_t i=0; i<buses.size(); ++i) {
        const auto& c = channels[i];
        output["buses"][buses[i]] = {{"gain",c.gain},{"muted",c.muted},{"solo",i != 0 && i == solo},
                                      {"pitch",c.pitch},{"lowPassHz",c.lowPassHz},{"highPassHz",c.highPassHz}};
    }
    return output;
}

MixSettings MixSettings::decode(const Json& data) {
    const auto spec = editor_commands::schema(fields(),{"gain","muted","solo","pitch","lowPassHz","highPassHz"});
    if (!data.is_object() || data.size()!=2 || !data.contains("schemaVersion") ||
        !data.at("schemaVersion").is_number_integer() || data.at("schemaVersion")!=1 ||
        !data.contains("buses") || !data.at("buses").is_object() || data.at("buses").size()!=buses.size())
        throw EditRejection("Choose a version 1 preset with all seven buses.");
    MixSettings result;
    for (std::size_t i=0; i<buses.size(); ++i) {
        if (!data.at("buses").contains(buses[i])) throw EditRejection("The preset is missing a required bus.");
        const auto& row = data.at("buses").at(buses[i]);
        EditRegistry::validate(row,spec);
        result.channels[i] = read(row,{});
        if (!row.at("solo").get<bool>()) continue;
        if (!i || result.solo || result.channels[i].muted) throw EditRejection("The preset has conflicting Solo settings.");
        result.solo = i;
    }
    return result;
}
}
