#include "plugins/narrative/AuthoringBindings.hpp"
#include "StoryDiagnostics.hpp"
#include "StorySourceFiles.hpp"
#include "editor/EditorContext.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender::narrative {

void AuthoringBindings::checkGameplay(const EditorContext& editor,const story::source::Files& files,
                                      const NarrativeProgram& program) const {
    const auto config=files.gameplay ? story::source::parse(*files.gameplay) : nlohmann::json{{"version",1}};
    const GameplayBindings routes(program,config,native);
    const auto& nodes=editor.scene().nodes;
    for (const auto& [id,module] : routes.modules())
        if (std::none_of(nodes.begin(),nodes.end(),[&](const auto& node){return node.id==module.node;}))
            throw std::invalid_argument("Missing gameplay node " + module.node + " for " + id);
}

} // namespace azurerender::narrative

namespace azurerender::story::diagnostics {
// Keep source locations for references even if a handler, port or field is
// missing. The complete binding pass runs once the graph has compiled.
void gameplayReferences(Report& report,const source::Files& files) {
    const auto config=source::parse(*files.gameplay);
    const auto& file=files.binding.gameplay.reference;
    if (config.contains("signals")) {
        for (const auto& row : config.at("signals"))
            if (row.contains("entry")) report.entries.insert(row.at("entry").at("next").get<std::string>());
    }
    if (!config.contains("modules")) return;
    std::size_t index=0;
    for (const auto& row : config.at("modules")) {
        const auto prefix="modules["+std::to_string(index++)+"].";
        const auto collect=[&](const std::string& key,bool read) {
            if (!row.contains(key)) return;
            std::size_t position=0;
            for (const auto& ref : row.at(key)) {
                const auto name=ref.get<std::string>();
                report.variable(name,"",prefix+key+"["+std::to_string(position++)+"]",read,!read,file);
                if (!read) report.externalWrites.insert(name);
            }
        };
        collect("reads",true);
        collect("writes",false);
    }
}
} // namespace azurerender::story::diagnostics
