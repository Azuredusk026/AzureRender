#pragma once
#include "ui/localization/Localization.hpp"
#include <string>
#include <string_view>

namespace azurerender::story {
// Shared editor terminology takes precedence. Plugin-only labels supply their
// translation here, including their stable ImGui suffix when applicable.
inline const char* label(const char* english, const char* traditional) {
    const auto* translated = ui::tr(english);
    if (ui::language() != ui::Language::English && std::string_view(translated)==english)
        return ui::tr(traditional);
    return translated;
}

inline const char* transitionLabel(std::string_view mode) {
    if (mode.empty()) return label("As Authored","依故事設定");
    if (mode=="off") return label("Bypass Transition","略過轉場");
    if (mode=="dissolve") return label("Cross Dissolve","交叉淡化");
    if (mode=="wipe") return label("Texture Wipe","紋理擦除");
    if (mode=="black") return label("Fade to Black","淡出至黑畫面");
    if (mode=="white") return label("White Flash","白色閃光");
    if (mode=="chromatic") return label("Chromatic Shift","色差位移");
    if (mode=="blur") return label("Soft Blur","柔和模糊");
    return label("Unknown Transition","未知轉場");
}

// Command results retain stable text for automation. Translate the messages
// that appear directly on the canvas or in the Story Graph status line.
inline const char* message(const std::string& text) {
    if (ui::language() == ui::Language::English) return ui::tr(text.c_str());
    static constexpr struct { const char *english, *traditional; } messages[] = {
        {"A hotspot has only one output.","熱點只有一個輸出。"},
        {"The hotspot has changed.","熱點已變更。"},
        {"The hotspot is already disconnected.","熱點已中斷連線。"},
        {"Select a command output.","請選取指令輸出。"},
        {"This output is already disconnected.","此輸出已中斷連線。"},
        {"This connection would create a cycle.","這條連線會形成迴圈。"},
        {"A node cannot connect to itself.","節點無法連接自己。"},
        {"The node no longer exists.","此節點已不存在。"},
        {"Only dialogue and choices can start an activity.","只有對話或選項可以啟動活動。"},
        {"The return port has changed.","活動的返回連接埠已變更。"},
        {"Connect a hotspot to the default input.","請將熱點連接到預設輸入。"},
        {"The hotspot is already connected to this node.","熱點已連接到這個節點。"},
        {"This connection already exists.","這條連線已存在。"},
        {"Story Graph changed. Try again.","故事圖已變更，請再試一次。"},
        {"Connect the remaining outputs or discard the draft first.","請連接剩餘的輸出或放棄草稿。"},
        {"An ending cannot have an outgoing connection.","結局無法連接後續節點。"},
        {"A story needs at least one node.","故事至少需要一個節點。"},
        {"Select a Story Asset.","請選取故事資產。"},
        {"Expected a Story v2 asset.","請開啟第二版故事資產。"},
        {"Open a Story Asset before attaching it.","掛載前請先開啟故事資產。"},
        {"The Story Asset moved. Refresh Project and open it again.","故事資產已移動。請重新整理專案後再開啟。"},
        {"Story changed outside this edit. Restore the original bytes or reload the source.","故事檔案已在外部變更。請還原原始內容或重新載入故事。"},
        {"Story binding changed. Reload the project source.","故事綁定已變更，請重新載入專案來源。"},
        {"Assign a Story Asset to this Story Director.","請先為故事導演指定故事資產。"},
        {"The command changed. Reopen the inspector.","指令已變更，請重新開啟節點屬性。"},
        {"Only dialogue can have choices.","只有對話可以加入選項。"},
        {"Connect the remaining outputs before saving.","儲存前請先連接剩餘的輸出。"},
        {"Connect the remaining outputs before playing.","播放前請先連接剩餘的輸出。"},
        {"Save or discard the current story before switching assets.","切換資產前請先儲存或放棄變更。"},
        {"Save or discard the current story before creating another.","建立故事前請先儲存或放棄變更。"},
        {"This Story Director already has a Story Asset.","這個故事導演已指定故事資產。"},
        {"Select a Story Asset in the project's Assets folder.","請選擇專案資產資料夾中的故事資產。"},
        {"Reassign the activity's return node before deleting it.","刪除前請重新指定活動的返回節點。"},
    };
    for (const auto& row : messages)
        if (text==row.english) return label(row.english,row.traditional);
    return ui::tr(text.c_str());
}

// The shared graph uses the original two-way language
// switch. Keep its compatibility setting local to each synchronous draw.
template<class Draw> auto drawSharedWidget(Draw draw) {
    const auto previous=ui::language();
    if (previous!=ui::Language::TraditionalChinese) return draw();
    struct Restore {
        ui::Language original;
        ~Restore() { ui::setLanguage(original); }
    } restore{previous};
    ui::setLanguage(ui::Language::Chinese);
    return draw();
}
} // namespace azurerender::story
