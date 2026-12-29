#pragma once
#include <nlohmann/json.hpp>
#include "runtime/UiCaption.hpp"
#include <map>
#include <set>
#include <string>

namespace azurerender {
class EditorContext;
namespace lua_data { struct ModuleBudget; }
namespace story {
namespace source { struct Files; }

// A check examines a separate source snapshot. It never publishes an
// invalid candidate, executes project Lua or mutates the editing history.
nlohmann::json checkSources(const EditorContext& context);

namespace diagnostics {
using Json=nlohmann::json;
struct Report {
    Json issues=Json::array();
    std::string root;
    std::map<std::string,std::string> locations;
    std::size_t nodes=0, reachable=0, errors=0, warnings=0, notes=0;

    void add(const char* severity, const char* code, const std::string& node,
             const std::string& field, const std::string& message, const std::string& file={});
    UiCaption::Fields defaults;
    bool rich=false;
    std::set<std::string> reads, writes;
    void variable(const std::string& name, const std::string& node, const std::string& field,
                  bool read, bool write, const std::string& file={});
    void caption(const std::string& text, const std::string& node, const std::string& field,
                 const std::string& file={}, const std::string* original=nullptr);
    Json result();
};
void flow(Report&, const Json&);
void skin(Report&, const EditorContext&, const source::Files&, const Json&, const std::string& name);
void resources(Report&, const EditorContext&, const source::Files&, const Json&, lua_data::ModuleBudget&);
} // namespace diagnostics
} // namespace story
} // namespace azurerender
