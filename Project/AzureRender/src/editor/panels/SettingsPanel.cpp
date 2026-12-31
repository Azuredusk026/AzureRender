#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "runtime/ProjectSettings.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <cstring>
#include <initializer_list>
#include <utility>
namespace azurerender {
void ImGuiEditorLayer::drawSettingsPanel(PanelContext& context) {
    if(!ImGui::Begin(ui::tr("设置###settings"),workspace_.open("settings"))){ImGui::End();return;}
    using Page = EditorSettingsPage;
    constexpr auto count = static_cast<std::size_t>(Page::Count);
    const char* categories[] = {ui::tr("编辑器偏好"), ui::tr("项目设置"), ui::tr("渲染诊断"),
                                ui::tr("内容辅助"), ui::tr("场景渲染")};
    static_assert(sizeof(categories) / sizeof(categories[0]) == count);
    auto& page = workspace_.settingsCategory;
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
    if (page == Page::SceneRendering) {
        drawSceneRendering(context);
        ImGui::End();
        return;
    }
    if(page == Page::Project){
        if(session_->context().isProject()){
            const auto& project=session_->context().project();
            ImGui::TextWrapped(ui::tr("项目：%s"),project.name.c_str());ImGui::TextWrapped(ui::tr("启动场景：%s"),project.startupScene.c_str());
            ImGui::TextWrapped(ui::tr("项目文档：%s"),project.file.u8string().c_str());
            ImGui::TextWrapped(ui::tr("保存位置：%s"),projectSettingsPath(project).u8string().c_str());
        }else ImGui::TextUnformatted(ui::tr("打开项目后可编辑项目设置。"));
        if(!session_->context().isProject()){ImGui::End();return;}
    }
    ui::sectionHeading(categories[static_cast<std::size_t>(page)],page == Page::Project?ui::tr("设置随项目保存。"):page == Page::Diagnostics?ui::tr("诊断只影响当前运行会话。"):ui::tr("偏好保存在当前用户配置目录。"));
    if (page == Page::Content && !session_->modelAvailable()) {
        ImGui::TextWrapped("%s", ui::tr("准备模型服务配置后，用以下参数启动编辑器。请替换路径。"));
        ImGui::TextWrapped("%s", "--set ai.enabled=true --ai-python \"python.exe\" --ai-config \"providers.json\"");
    }
    ui::searchField("##settings-search",ui::tr("搜索名称或说明"),settingsFilter_);observeWidget("settings.search");
    auto& registry=session_->settings();const auto descriptors=registry.descriptionSnapshot();
    const auto source=page == Page::Project?SettingSource::Project:page == Page::Diagnostics?SettingSource::Console:SettingSource::UserFile;
    const bool persistent=page != Page::Diagnostics;
    const auto footerHeight=persistent?ImGui::GetFrameHeightWithSpacing()*2:0.F;
    ImGui::BeginChild("settings-fields",{0,-footerHeight},ImGuiChildFlags_None);
    const auto* developerLabel = ui::tr("开发者工具（重启后显示控件目录）");
    if (page == Page::Preferences && (settingsFilter_.PassFilter(developerLabel) ||
                                      settingsFilter_.PassFilter("editor.developerTools"))) {
        bool enabled = developerTools_.enabled();
        if (ImGui::Checkbox(developerLabel, &enabled)) {
            try {
                developerTools_.save(enabled);
                settingDiagnostic_.clear();
            } catch (const std::exception& error) { settingDiagnostic_ = error.what(); }
        }
        observeWidget("settings.developerTools");
        ImGui::Separator();
    }
    for(const auto& field:descriptors->items()) {
        if(!field.value().value("editorVisible",true))continue;
        const bool editor=field.key().rfind("editor.",0)==0;
        const bool ai=field.key().rfind("ai.",0)==0;
        if((page == Page::Preferences&&!editor)||(page == Page::Project&&!projectSetting(field.key()))||(page == Page::Content&&!ai)||(page == Page::Diagnostics&&(editor||ai||projectSetting(field.key()))))continue;
        const auto* description = ui::tr(field.value().at("description").get_ref<const std::string&>().c_str());
        if (!settingsFilter_.PassFilter(field.key().c_str()) && !settingsFilter_.PassFilter(description)
            && !settingsFilter_.PassFilter(field.value().at("description").get_ref<const std::string&>().c_str())) continue;
        ui::ScopedId id(field.key().c_str());const auto& d=field.value();auto value=d.at("pending");
        const bool restart = source == SettingSource::Project && d.value("projectRestart", false);
        if (restart && !d.at("restartProjectValue").is_null()) value = d.at("restartProjectValue");
        ImGui::TextWrapped("%s", description);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", field.key().c_str());
        if (d.at("startupOnly").get<bool>()) {
            const auto* hint = restart ? ui::tr("保存项目设置后重启生效") : ui::tr("启动时生效");
            ImGui::TextDisabled("%s", hint);
        }
        if (field.key() == "render.qualityTier")
            ImGui::TextWrapped("%s", ui::tr("单项设置优先，清除后跟随档位。"));
        if (d.value("pendingInherited", false)) ImGui::TextDisabled("%s", ui::tr("由画质档位提供"));
        bool changed=false;
        {ui::ScopedDisabled disabled(d.at("readOnly").get<bool>() || (d.at("startupOnly").get<bool>() && !restart));
        ui::propertyRow(ui::tr("数值"),ui::UiMetrics::fromScale(dpi_),[&] {
            const auto choice = [&](std::initializer_list<std::pair<int, const char*>> choices) {
                const int current = value.get<int>();
                const char* selected = ui::tr("无效值");
                for (const auto& [number, label] : choices) if (number == current) selected = label;
                if (ImGui::BeginCombo("##value", selected)) {
                    for (const auto& [number, label] : choices) {
                        if (ImGui::Selectable(label, number == current)) {
                            value = number;
                            changed = true;
                        }
                        observeWidget("setting." + field.key() + "." + std::to_string(number));
                        if (number == current) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            };
            if (field.key() == "render.qualityTier") {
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
            } else if(field.key()=="editor.language"){
                int v=value.get<int>();const char* names[]={"简体中文","English"};
                if(ImGui::BeginCombo("##value",names[v])){
                    for(int option=0;option<2;++option){if(ImGui::Selectable(names[option],option==v)){v=option;changed=true;}
                        observeWidget("settings.language."+std::to_string(option));}
                    ImGui::EndCombo();
                }
                value=v;if(changed)settingsSaveRequested_=true;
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
        });
        if (changed) {
            const auto result = session_->edit("settings.set", {{"name", field.key()}, {"value", value},
                {"source", settingSourceName(source)}, {"onRestart", restart}});
            settingDiagnostic_ = result ? std::string() : session_->lastError();
        }
        if (ui::button(ui::tr("清除本层设置"))) {
            const auto result = session_->edit("settings.reset", {{"name", field.key()},
                {"source", settingSourceName(source)}, {"onRestart", restart}});
            settingDiagnostic_ = result ? std::string() : session_->lastError();
        }
        observeWidget("setting.reset."+field.key());}
        const auto active=d.at("source").get<std::string>();
        ImGui::TextDisabled(ui::tr("当前来源：%s"),ui::tr(active.c_str()));
        if (restart && d.value("restartChanged", false))
            ImGui::TextDisabled(ui::tr("本次运行值：%s"), d.at("value").dump().c_str());
        observeWidget("setting.source."+field.key());
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",d.at("value").dump().c_str());
        ImGui::Separator();
    }
    ImGui::EndChild();
    if(persistent){
        if(ui::button(page == Page::Project?ui::tr("保存项目设置"):ui::tr("保存个人偏好"))){
            if(page == Page::Project){const auto result=session_->edit("settings.project-save");settingDiagnostic_=result?std::string():session_->lastError();}
            else settingsSaveRequested_=true;
        }
        observeWidget("settings.save");
    }
    ui::resultMessage(settingDiagnostic_,true);ImGui::End();
}
}
#endif
