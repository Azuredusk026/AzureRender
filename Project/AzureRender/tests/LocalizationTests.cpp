#include "ui/localization/Localization.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace azurerender::ui;

namespace {
void expect(const char* input, Language target, std::string_view expected) {
    const auto* result = translate(input, target);
    if (!result || result != expected)
        throw std::runtime_error(std::string(input) + " -> " + (result ? result : "(null)") +
                                 ", expected " + std::string(expected));
}
}

int main() try {
    static_assert(static_cast<int>(Language::English) == 0);
    static_assert(static_cast<int>(Language::TraditionalChinese) == 1);
    if (language() != Language::English || std::string_view(tr("保存")) != "Save") return 1;
    const auto* retained = tr("场景###viewport");
    constexpr struct { const char* english; const char* traditional; } captions[] = {
        {"File", "檔案"}, {"Edit", "編輯"}, {"Assets", "資產"}, {"GameObject", "遊戲物件"},
        {"Component", "元件"}, {"Window", "視窗"}, {"Help", "說明"}, {"Tools", "工具"},
        {"Save All", "全部儲存"}, {"Build Settings", "建置設定"}, {"Project Settings", "專案設定"},
        {"Preferences", "偏好設定"}, {"General", "一般"}, {"Rendering", "渲染"},
        {"Hierarchy", "層級"}, {"Scene", "場景"}, {"Inspector", "屬性檢視器"},
        {"Project", "專案"}, {"Console", "主控台"}, {"Lighting", "光照"},
        {"Render Graph", "渲染圖"}, {"Package Manager", "套件管理員"}, {"Layouts", "版面配置"},
        {"View Tool", "檢視工具"}, {"Pivot", "樞紐點"}, {"Center", "中心"}, {"Local", "區域"}, {"Global", "全域"},
        {"Grid Snap", "貼齊格線"}, {"Play", "播放"}, {"Pause", "暫停"}, {"Step", "逐格播放"},
        {"Search", "搜尋"}, {"Layout", "版面"}, {"Frame Selected", "聚焦所選物件"},
        {"Add Component", "新增元件"}, {"Mesh Renderer", "網格渲染器"}, {"Physics", "物理"},
        {"Rigidbody", "剛體"}, {"Character Controller", "角色控制器"}, {"Hinge Joint", "鉸鏈關節"},
        {"Animation", "動畫"}, {"Animator", "動畫控制器"}, {"Audio", "音訊"},
        {"Audio Source", "音訊來源"}, {"Audio Mixer Routing", "音訊混音器路由"},
        {"UI Document", "UI 文件"}, {"Particle System", "粒子系統"},
        {"Effects/Screen Effects", "特效/螢幕特效"}, {"Script (Lua / C#)", "指令碼 (Lua / C#)"},
        {"Interactable", "可互動物件"}, {"Open in %s", "在 %s 中開啟"},
    };
    for (const auto& [english, traditional] : captions) {
        expect(english, Language::TraditionalChinese, traditional);
        expect(traditional, Language::English, english);
    }
    if (language() != Language::English) return 2;
    setLanguage(Language::TraditionalChinese);
    if (std::string_view(retained) != "Scene###viewport" ||
        std::string_view(tr("场景###viewport")) != "場景###viewport") return 3;
    expect("Save##with-id", language(), "儲存##with-id");
    expect("Preferences###settings", language(), "偏好設定###settings");
    expect("包管理器###package-manager", language(), "套件管理員###package-manager");
    expect("环境###environment", language(), "光照###environment");
    expect("发布项目###build", language(), "建置設定###build");
    expect("动画预览###animation", language(), "動畫###animation");
    expect("Asset Browser###assets", language(), "專案###assets");
    expect("Project: %s", language(), "專案：%s");
    expect("Select one object to add a component.", language(), "請只選取一個遊戲物件，再新增元件。");
    expect("Stop the preview first.", language(), "請先結束播放模式。");
    expect("Select an asset in the Asset Browser.", language(), "請在專案視窗中選取一項資產。");
    expect("NPR Study###npr-study", language(), "NPR 研究###npr-study");
    expect("Local Lighting  %.2f", language(), "局部補光  %.2f");
    expect("Freeze Graph", language(), "凍結渲染圖");
    expect("mipFilter", language(), "多級紋理過濾");
    expect("Mip bias", language(), "多級紋理偏移");
    expect("user-defined.asset###asset", language(), "user-defined.asset###asset");
    if (tr(nullptr)) return 4;
    setLanguage(Language::Chinese);
    expect("Save", language(), "保存");
    expect("Audio Source", language(), "音频源");
    expect("Third Person Camera", language(), "第三人称相机");
    expect("文件", Language::English, "File");
    expect("场景层级###outliner", Language::English, "Hierarchy###outliner");
    expect("环境###environment", Language::English, "Lighting###environment");
    expect("项目：%s", Language::English, "Project: %s");
    try {
        setLanguage(static_cast<Language>(99));
        return 5;
    } catch (const std::invalid_argument&) {
        if (language() != Language::Chinese) return 6;
    }
    std::cout << "Unity captions, preferences, aliases, stable panel IDs and formatting passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 7;
}
