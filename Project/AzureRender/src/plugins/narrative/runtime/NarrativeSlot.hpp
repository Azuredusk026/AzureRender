#pragma once

#include "reflection/Registry.hpp"
#include "narrative/CheckpointFormat.hpp"
#include "runtime/ProjectSaveStore.hpp"

#include <stdexcept>

namespace azurerender::narrative {

// Director, graph and logical slot are stable across backends and stage
// adapters. The short physical key is only an index: compare all three names
// before reading or replacing a checkpoint, even after a hash collision.
class NarrativeSlot final {
public:
    using Json = nlohmann::json;
    NarrativeSlot(std::string director, std::string graph, const std::string& slot)
        : scope_{{"director",std::move(director)},{"program",std::move(graph)},{"slot",slot}} {
        if (slot.empty() || slot.size()>54 ||
            slot.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_")!=std::string::npos)
            throw std::invalid_argument("Invalid narrative slot name");
        location_="narrative2-"+std::to_string(reflection::stableId(scope_.dump()));
    }

    Json read(const ProjectSaveStore& store) const {
        const auto current=observe(store);
        if (!current.bytes->empty()) return current.payload.at("checkpoint");

        // The first format had project-wide names. It is a read-only
        // fallback and can only be imported by the corresponding program.
        const auto previous=store.read("narrative-"+scope_.at("slot").get<std::string>());
        if (previous.is_null()) return nullptr;
        const auto& story=previous.contains("story") ? previous.at("story") : previous;
        return story.at("program")==scope_.at("program") ? previous : Json(nullptr);
    }

    void write(const ProjectSaveStore& store, Json checkpoint) const {
        const auto current=observe(store);
        Json data{{"version",2},{"scope",scope_},{"checkpoint",std::move(checkpoint)}};
        if (!store.publishIfCurrent(location_,*current.bytes,data))
            throw std::runtime_error("Narrative slot changed during save");
    }

private:
    Json scope_;
    std::string location_;

    ProjectSaveSnapshot observe(const ProjectSaveStore& store) const {
        auto current=store.observe(location_);
        if (!current.bytes) throw std::invalid_argument("Protected narrative slot");
        if (!current.bytes->empty()) {
            const auto& data=current.payload;
            if (!checkpoint::version(data,2) || data.size()!=3 || data.at("scope")!=scope_ ||
                !checkpoint::gameplay(data.at("checkpoint")) ||
                data.at("checkpoint").at("story").at("program")!=scope_.at("program"))
                throw std::invalid_argument("Narrative slot identity or version mismatch");
        }
        return current;
    }
};
} // namespace azurerender::narrative
