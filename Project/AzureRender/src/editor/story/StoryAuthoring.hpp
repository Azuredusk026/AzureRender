#pragma once

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace azurerender {
class EditorContext;
class WorkbenchPresetService;

namespace story {

struct StorySource {
    std::filesystem::path path;
    nlohmann::json wrapper;
    nlohmann::json value;
    std::string bytes;
};

// Locate the project's Story v2 table through the normal script library set.
// The returned value is the authored document without the dataset envelope.
StorySource loadSource(const EditorContext& context);

// A compact, editor-facing snapshot. The authored document is retained so the
// writing panel and graph use one validated source of truth.
nlohmann::json describeSource(const EditorContext& context);

// Apply one declared writing operation, validate it with StoryDocument and
// write the existing .azluadata asset. The workbench preview is refreshed when
// it is already bound to this document.
nlohmann::json patchNode(EditorContext& context, WorkbenchPresetService& workbench,
                        const nlohmann::json& parameters);

// Session checkpoint for EditRegistry. The asset bytes and path are restored
// as one replacement, along with the matching Workbench time sample.
std::function<void()> checkpoint(EditorContext& context, WorkbenchPresetService* workbench = nullptr);

} // namespace story
} // namespace azurerender
