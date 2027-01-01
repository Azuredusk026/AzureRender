#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/shell/ShortcutBindings.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "runtime/ProjectSettings.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <cstring>
#include <initializer_list>
#include <utility>
namespace azurerender {
namespace {
const char* shortcutLabel(const std::string& key) {
    if (key == "editor.shortcuts.move") return ui::tr("移动工具");
    if (key == "editor.shortcuts.rotate") return ui::tr("旋转工具");
    if (key == "editor.shortcuts.scale") return ui::tr("缩放工具");
    if (key == "editor.shortcuts.select") return ui::tr("View Tool");
    return ui::tr("聚焦选择");
}
}

void ImGuiEditorLayer::drawSettingsPanel(PanelContext& context) {
    auto& state = settingsState_;
    using Page = EditorSettingsPage;
    auto& page = workspace_.settingsCategory;
    const auto* title = page == Page::Preferences ? "Preferences###settings" :
                        state.dirty() ? "Project Settings *###settings" : "Project Settings###settings";
    // Menus and workspace observations resolve the same key as the dock tab.
    for (auto& panel : workspace_.panels()) {
        if (panel.id != "settings") continue;
        if (panel.title != title) panel.title = title;
        break;
    }
    if (!ImGui::Begin(ui::tr(title), workspace_.open("settings"))) { ImGui::End(); return; }
    constexpr auto count = static_cast<std::size_t>(Page::Count);
    const char* categories[] = {ui::tr("Preferences"), ui::tr(state.dirty() ? "Project Settings *" : "Project Settings"), ui::tr("渲染诊断"),
                                ui::tr("内容辅助"), ui::tr("场景渲染")};
    static_assert(sizeof(categories) / sizeof(categories[0]) == count);
    if (ImGui::BeginCombo(ui::tr("设置分类"), categories[static_cast<std::size_t>(page)])) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto category = static_cast<Page>(i);
            if (ImGui::Selectable(categories[i], page == category)) page = category;
            observeWidget("settings.category." + std::to_string(i));
            if (page == category) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    observeWidget("settings.category");
    if (state.show(page)) settingsFilter_.Clear();
    if (page == Page::SceneRendering) {
        drawSceneRendering(context);
        ImGui::End();
        return;
    }
    if (page == Page::Project) {
        if (!session_->context().isProject()) {
            ImGui::TextWrapped("%s", ui::tr("打开项目后可编辑项目设置。"));
            ImGui::End();
            return;
        }
        const auto& project = session_->context().project();
        ImGui::TextWrapped(ui::tr("项目：%s"), project.name.c_str());
        if (ImGui::TreeNode(ui::tr("项目路径与启动场景"))) {
            ImGui::TextWrapped(ui::tr("启动场景：%s"), project.startupScene.c_str());
            ImGui::TextWrapped(ui::tr("项目文档：%s"), project.file.u8string().c_str());
            ImGui::TextWrapped(ui::tr("保存位置：%s"), projectSettingsPath(project).u8string().c_str());
            ImGui::TreePop();
        }
        const bool locked = session_->playing() || session_->building() || session_->reimporting() || session_->gizmo().active();
        const bool disabled = !state.dirty() || locked;
        const auto* why = ui::tr(!state.dirty() ? "项目设置没有待保存的修改。" : "请先结束预览、构建、重新导入或变换操作。");
        if (ui::button(ui::tr("保存项目设置"), {ui::ButtonVariant::Primary, false, disabled})) state.save(*session_);
        observeWidget("settings.save");
        ui::disabledHint(disabled, why);
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("恢复已保存设置")));
        if (ui::button(ui::tr("恢复已保存设置"), {ui::ButtonVariant::Default, false, disabled}))
            state.restore(*session_);
        observeWidget("settings.restore");
        ui::disabledHint(disabled, why);
        if (state.dirty()) {
            ui::statusText(ui::tr("项目设置未保存，切换项目或退出会放弃修改。"), ui::StatusKind::Warning);
            observeWidget("settings.dirty");
        } else {
            ui::statusText(ui::tr(state.restartPending() ? "已保存，重启后生效。" : "项目设置没有待保存的修改。"),
                           state.restartPending() ? ui::StatusKind::Info : ui::StatusKind::Neutral);
            observeWidget("settings.clean");
        }
    } else if (page == Page::Diagnostics) {
        ui::statusText(ui::tr("诊断只影响当前运行会话。"), ui::StatusKind::Neutral);
    } else {
        if (state.preferenceSaveError.empty()) {
            ui::statusText(ui::tr("个人偏好立即生效并自动保存。需重启的设置另有标记。"), ui::StatusKind::Info);
            observeWidget("settings.automatic");
        } else {
            ui::statusText(ui::tr("个人偏好自动保存失败。"), ui::StatusKind::Error);
            ui::resultMessage(state.preferenceSaveError, true);
            if (ui::button(ui::tr("重试保存"))) settingsSaveRequested_ = true;
            observeWidget("settings.retry");
        }
    }
    if (page == Page::Content && !session_->modelAvailable()) {
        ImGui::TextWrapped("%s", ui::tr("准备模型服务配置后，用以下参数启动编辑器。请替换路径。"));
        ImGui::TextWrapped("%s", "--set ai.enabled=true --ai-python \"python.exe\" --ai-config \"providers.json\"");
    }
    ui::searchField("##settings-search",ui::tr("搜索名称或说明"),settingsFilter_);observeWidget("settings.search");
    auto& registry=session_->settings();const auto descriptors=registry.descriptionSnapshot();
    const auto source=page == Page::Project?SettingSource::Project:page == Page::Diagnostics?SettingSource::Console:SettingSource::UserFile;
    ui::resultMessage(state.diagnostic, true);
    ImGui::BeginChild("settings-fields");
    const auto* developerLabel = ui::tr("开发者工具（重启后显示控件目录）");
    if (page == Page::Preferences && (settingsFilter_.PassFilter(developerLabel) ||
                                      settingsFilter_.PassFilter("editor.developerTools"))) {
        bool enabled = developerTools_.enabled();
        if (ImGui::Checkbox(developerLabel, &enabled)) {
            try {
                developerTools_.save(enabled);
                state.diagnostic.clear();
            } catch (const std::exception& error) { state.diagnostic = error.what(); }
        }
        observeWidget("settings.developerTools");
        ImGui::Separator();
    }
    for(const auto& field:descriptors->items()) {
        if(!field.value().value("editorVisible",true))continue;
        const bool editor=field.key().rfind("editor.",0)==0;
        const bool ai=field.key().rfind("ai.",0)==0;
        if((page == Page::Preferences&&!editor)||(page == Page::Project&&!projectSetting(field.key()))||(page == Page::Content&&!ai)||(page == Page::Diagnostics&&(editor||ai||projectSetting(field.key()))))continue;
        const bool shortcut = studio::shortcut(field.key());
        const auto* description = shortcut ? shortcutLabel(field.key()) :
            ui::tr(field.value().at("description").get_ref<const std::string&>().c_str());
        if (!settingsFilter_.PassFilter(field.key().c_str()) && !settingsFilter_.PassFilter(description)
            && !(shortcut && settingsFilter_.PassFilter(ui::tr("场景快捷键")))
            && !settingsFilter_.PassFilter(field.value().at("description").get_ref<const std::string&>().c_str())) continue;
        ui::ScopedId id(field.key().c_str());const auto& d=field.value();auto value=d.at("pending");
        const bool startup = d.at("startupOnly").get<bool>();
        const bool restart = source == SettingSource::Project && d.value("projectRestart", false);
        const bool readOnly = d.at("readOnly").get<bool>();
        const bool locked = readOnly || (startup && !restart);
        const auto* reason = ui::tr(readOnly ? "此设置为只读。" : "此项仅在启动时读取，运行中只读。");
        const auto& layers = d.at("layers");
        const auto* sourceName = settingSourceName(source);
        const bool assigned = restart ? !d.at("restartProjectValue").is_null() : layers.contains(sourceName);
        if (assigned) value = restart ? d.at("restartProjectValue") : layers.at(sourceName);
        if (shortcut) ImGui::TextWrapped("%s · %s", ui::tr("场景快捷键"), description);
        else ImGui::TextWrapped("%s", description);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", field.key().c_str());
        if (startup || restart) {
            ui::statusText(ui::tr(restart ? "需重启 · 保存项目设置后重启生效" : "需重启 · 运行中只读"),
                           ui::StatusKind::Warning);
            observeWidget("setting.restart." + field.key());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", restart ? ui::tr("保存项目设置后重启生效") : reason);
        }
        if (field.key() == "render.qualityTier")
            ImGui::TextWrapped("%s", ui::tr("单项设置优先，清除后跟随档位。"));
        if (d.value("pendingInherited", false)) ImGui::TextDisabled("%s", ui::tr("由画质档位提供"));
        bool changed=false;
        {ui::ScopedDisabled disabled(locked);
        ui::propertyRow(ui::tr("数值"),ui::UiMetrics::fromScale(dpi_),[&] {
            const auto choice = [&](std::initializer_list<std::pair<int, const char*>> choices,
                                    const char* widgetPrefix = nullptr) {
                const int current = value.get<int>();
                const char* selected = ui::tr("无效值");
                for (const auto& [number, label] : choices) if (number == current) selected = label;
                if (ImGui::BeginCombo("##value", selected)) {
                    for (const auto& [number, label] : choices) {
                        if (ImGui::Selectable(label, number == current)) {
                            value = number;
                            changed = true;
                        }
                        const auto prefix = widgetPrefix ? std::string(widgetPrefix) : "setting." + field.key() + ".";
                        observeWidget(prefix + std::to_string(number));
                        if (number == current) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            };
            if (shortcut) {
                if (ImGui::BeginCombo("##value", value.get_ref<const std::string&>().c_str())) {
                    for (char letter = 'A'; letter <= 'Z'; ++letter) {
                        const auto key = std::string(1, letter);
                        const nlohmann::json proposed = key;
                        const auto conflict = studio::shortcutConflict(*descriptors, field.key(), sourceName, &proposed);
                        const auto caption = conflict.empty() ? key : key + " · " + shortcutLabel(conflict);
                        if (ImGui::Selectable(caption.c_str(), key == value,
                            conflict.empty() ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled)) {
                            value = key;
                            changed = true;
                        }
                        observeWidget("setting." + field.key() + "." + key);
                        if (key == value) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            } else if (field.key() == "render.qualityTier") {
                choice({{-1, ui::tr("沿用项目配置")}, {0, ui::tr("低 · 边缘过滤")},
                        {1, ui::tr("平衡 · 2× MSAA")}, {2, ui::tr("高 · 4× MSAA")}});
            } else if (field.key() == "render.msaaSamples") {
                choice({{2, "2× MSAA"}, {4, "4× MSAA"}});
            } else if (field.key() == "render.mainLightShadowQuality") {
                choice({{0, ui::tr("禁用主光阴影")}, {1, ui::tr("2048 · 两级联")}, {2, ui::tr("4096 · 四级联")}});
            } else if (field.key() == "render.mainLightShadowFilter") {
                choice({{0, ui::tr("接触硬化软阴影")}, {1, ui::tr("硬阴影")},
                        {2, ui::tr("双线性深度比较")}, {3, ui::tr("三角核 · 宽度 3")},
                        {4, ui::tr("三角核 · 宽度 5")}, {5, ui::tr("三角核 · 宽度 7")}});
            } else if (field.key() == "editor.language") {
                choice({{static_cast<int>(ui::Language::English), "English (Unity)"},
                        {static_cast<int>(ui::Language::TraditionalChinese), "繁體中文"}}, "settings.language.");
            }
            else if(field.key()=="render.diagnosticView"){
                const auto& modes=session_->viewportDiagnosticModes();
                const auto current=value.get<std::size_t>();
                const auto count=std::min(modes.size(),d.at("maximum").get<std::size_t>()+1);
                const auto* label=current<count?ui::tr(modes[current].c_str()):ui::tr("当前渲染器不支持此模式");
                if(ImGui::BeginCombo("##value",label)){
                    for(std::size_t option=0;option<count;++option){
                        if(ImGui::Selectable(ui::tr(modes[option].c_str()),option==current)){value=option;changed=true;}
                        observeWidget("setting.render.diagnosticView."+std::to_string(option));
                    }
                    ImGui::EndCombo();
                }
            }
            else if(value.is_boolean()){bool v=value.get<bool>();changed=ImGui::Checkbox("##value",&v);value=v;}
            else if(value.is_number_integer()){std::int64_t v=value.get<std::int64_t>();changed=ImGui::InputScalar("##value",ImGuiDataType_S64,&v);value=v;}
            else if(value.is_number()){float v=value.get<float>();changed=ImGui::InputFloat("##value",&v,0,0,"%.3f");value=v;}
            else {std::array<char,1024> buffer{};const auto text=value.get<std::string>();std::memcpy(buffer.data(),text.data(),std::min(text.size(),buffer.size()-1));changed=ImGui::InputText("##value",buffer.data(),buffer.size());value=buffer.data();}
            observeWidget("setting."+field.key());
            ui::disabledHint(locked, reason);
        });
        if (changed) {
            const auto result = session_->edit("settings.set", {{"name", field.key()}, {"value", value},
                {"source", settingSourceName(source)}, {"onRestart", restart}});
            state.diagnostic = result ? std::string() : session_->lastError();
        }
        const auto conflict = shortcut && assigned ?
            studio::shortcutConflict(*descriptors, field.key(), sourceName) : std::string();
        if (ui::button(ui::tr("清除本层设置"), {ui::ButtonVariant::Default, false, !assigned || !conflict.empty()})) {
            const auto result = session_->edit("settings.reset", {{"name", field.key()},
                {"source", settingSourceName(source)}, {"onRestart", restart}});
            state.diagnostic = result ? std::string() : session_->lastError();
        }
        observeWidget("setting.reset."+field.key());
        if (!conflict.empty()) {
            ui::disabledHint(true, ui::tr("请先更改冲突的快捷键。"));
            ImGui::TextWrapped(ui::tr("重置会与“%s”的快捷键冲突。请先更改该绑定。"), shortcutLabel(conflict));
            observeWidget("setting.conflict." + field.key());
        } else ui::disabledHint(locked || !assigned, locked ? reason : ui::tr("此层没有单独设置的值。"));
        }
        const auto active=d.at("source").get<std::string>();
        ImGui::TextDisabled(ui::tr("当前来源：%s"),ui::tr(active.c_str()));
        if ((restart && d.value("restartChanged", false)) || (assigned && value != d.at("value")))
            ImGui::TextDisabled(ui::tr("本次运行值：%s"), d.at("value").dump().c_str());
        observeWidget("setting.source."+field.key());
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",d.at("value").dump().c_str());
        ImGui::Separator();
    }
    ImGui::EndChild();
    ImGui::End();
}
}
#endif
