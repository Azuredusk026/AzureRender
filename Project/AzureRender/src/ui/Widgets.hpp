#pragma once
#include "UiMetrics.hpp"
#include "ThemeTokens.hpp"
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>
namespace azurerender::ui {
// The atlas owns both faces. A host without a title face keeps the current font.
inline constexpr char boldFontName[] = "Azure Studio SemiBold";
void pushBoldFont(float baseSize = 0);
void popBoldFont();

enum class ButtonVariant { Default, Toolbar, Primary, Danger };
struct ButtonOptions { ButtonVariant variant=ButtonVariant::Default;bool selected=false,disabled=false;std::string tooltip;ImVec2 size{0,0}; };
bool disabledHint(bool disabled, const char* reason);
bool button(const char* label,const ButtonOptions& options={});

// Pair every begin with end, even when clipped. Explicit heights are in screen pixels.
// Use SameLine between tools. A separator supplies spacing on both sides itself.
bool beginToolbarStrip(const char* id, float height = 0);
void endToolbarStrip();
void toolbarSeparator();
void toolbarOverflowMenu(const char* id, const std::function<void()>& drawItems,
                         const char* tooltip = "More options");

// One line of literal path components. Hidden ancestors remain accessible from the ellipsis.
// Width is a screen-pixel limit (zero uses available space). A click returns the original zero-based index.
std::optional<std::size_t> breadcrumbBar(const char* id, const std::vector<std::string>& levels, float width = 0);

enum class ConflictAction { None, ReloadFromDisk, OverwriteDisk, Dismiss };
// Draw while the document has an external edit. The owner handles all file operations and visibility.
// Dismiss keeps both copies intact. An empty message uses the localized explanation.
ConflictAction conflictBanner(const char* id, const std::string& message = {});

// Returns true only for a changed selection. The caller owns the index.
bool segmentedControl(const char* id, const std::vector<const char*>& labels, int& current);
// A single part for icon groups with independent commands, tooltips and hit targets.
bool segmentButton(const char* label, int index, int count, bool selected, ImVec2 size = {});

// One native field per scope. Finish an open combo before leaving the scope.
// The outline never submits a second item or changes the active navigation ID.
class FieldFrame final {
public:
    FieldFrame();
    ~FieldFrame();
    FieldFrame(const FieldFrame&) = delete;
    FieldFrame& operator=(const FieldFrame&) = delete;
    bool popupOpen = false;
};
bool checkbox(const char* id, bool* value, bool mixed = false);
bool combo(const char* label,int* current,const char* items);
bool inputText(const char* label,std::string& value,ImGuiInputTextFlags flags=0);
bool inputTextMultiline(const char* label,std::string& value,ImVec2 size);
// Reserves the left column and leaves the cursor on the same line for the editor.
void propertyLabel(const char* label, const UiMetrics& metrics, const char* unit = nullptr, bool mixed = false);
void propertyRow(const char* label,const UiMetrics& metrics,const std::function<void()>& draw);
void resultMessage(const std::string& message,bool failed);
void sectionHeading(const char* title,const char* description="");
void card(const char* id,const std::function<void()>& draw);
void taskFeedback(const std::string& stage,const char* detail="");
enum class StatusKind { Neutral, Info, Warning, Error, Success };
bool searchField(const char* id,const char* hint,ImGuiTextFilter& filter,std::optional<float> width = {});
void nextToolbarItem(float width);
float buttonWidth(const char* label);
void statusText(const char* text,StatusKind kind);
void emptyState(const char* title,const char* detail="");
void previewPlaceholder(const char* label,ImVec2 size);

enum class EmptyStateAction { None, Primary, Secondary };
struct EmptyStateCardSpec {
    std::string title, description, primary, secondary;
    bool primaryDisabled = false, secondaryDisabled = false;
    std::string primaryTooltip, secondaryTooltip;
};
// Occupies the remaining content region. Omit secondary to show a single action.
EmptyStateAction emptyStateCard(const EmptyStateCardSpec& spec);

enum class AssetBindingAction { None, SelectObject, Ping, Save };
struct AssetBindingBarSpec {
    std::string asset, boundTo; // Empty boundTo denotes an unbound asset.
    bool dirty = false;
    std::function<void()> selectObject;
};
// SelectObject also invokes selectObject when supplied. The owner handles Ping and Save.
// Save remains the last item for panels that observe its hit rectangle.
AssetBindingAction assetBindingBar(const AssetBindingBarSpec& spec);

struct NodeCreateEntry {
    std::string id, label, category;
};
// Popup contents. The owner retains the filter and receives a stable type ID on selection.
std::optional<std::string> nodeCreateMenu(const char* id, const std::vector<NodeCreateEntry>& entries,
                                          std::string& searchFilter);
}
