#include "editor/ImGuiEditorLayer.hpp"
#include "assets/image/ImageCodec.hpp"
#include "ui/PreviewImage.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
namespace {
namespace fs = std::filesystem;

const char* stageTitle(const std::string& stage) {
    if (stage == "preflight") return ui::tr("检查安装与输出目录");
    if (stage == "project") return ui::tr("复制项目挂载");
    if (stage == "validate-project") return ui::tr("检查项目副本");
    if (stage == "runtime") return ui::tr("复制运行库和引擎资源");
    if (stage == "validate-package") return ui::tr("检查随包项目");
    if (stage == "index") return ui::tr("计算文件摘要");
    if (stage == "startup") return ui::tr("启动独立游戏并读回画面");
    if (stage == "verify") return ui::tr("逐项复核清单");
    if (stage == "archive") return ui::tr("写入便携 ZIP");
    if (stage == "verify-archive") return ui::tr("逐项读回 ZIP");
    if (stage == "commit") return ui::tr("提交发行包");
    if (stage == "playing") return ui::tr("试玩中，关闭游戏窗口后返回");
    if (stage == "finished") return ui::tr("正在读取发布回执");
    if (stage.rfind("[stage]", 0) == 0) return stage.c_str();
    return ui::tr("启动发布工具");
}

void drawStages(const GameBuildStatus& status, GameBuildAction action) {
    const auto theme = ui::ThemeTokens::dark();
    ImGui::TextColored(theme.accent, "%s", stageTitle(status.stage));
    if (status.cancelRequested)
        ui::statusText(ui::tr("已请求取消，等待当前步骤结束。"), ui::StatusKind::Warning);
    if (status.stage == "playing") return;
    std::vector<std::string> stages;
    if (action == GameBuildAction::Publish) {
        stages = {"preflight", "project", "validate-project", "runtime", "validate-package", "index"};
        if (status.options.testLaunch) stages.emplace_back("startup");
    }
    stages.emplace_back("verify");
    if (status.options.archive) {
        if (action == GameBuildAction::Publish) stages.emplace_back("archive");
        stages.emplace_back("verify-archive");
    }
    if (action == GameBuildAction::Publish) stages.emplace_back("commit");
    const auto active = std::find(stages.begin(), stages.end(), status.stage);
    if (active == stages.end()) return;
    // One segment per real stage. No estimate of bytes copied or time remaining.
    const auto start = ImGui::GetCursorScreenPos();
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto stride = width / static_cast<float>(stages.size());
    const auto height = ImGui::GetFontSize() * 0.32F;
    for (auto i = stages.begin(); i != stages.end(); ++i) {
        const auto x = start.x + static_cast<float>(i - stages.begin()) * stride;
        const auto color = i == active ? theme.warning : (i < active ? theme.accent : theme.border);
        const ImVec2 min{x, start.y}, max{x + std::max(1.F, stride - 3.F), start.y + height};
        ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::GetColorU32(color), 2.F);
        if (ImGui::IsMouseHoveringRect(min, max)) ImGui::SetTooltip("%s", stageTitle(*i));
    }
    ImGui::Dummy({width, height});
}

const char* resultTitle(const GameBuildResult& result) {
    if (result.cancelled) return ui::tr("已取消");
    if (result.action == GameBuildAction::Verify) return result.passed ? ui::tr("复核通过") : ui::tr("复核失败");
    if (result.action == GameBuildAction::Play) return result.passed ? ui::tr("试玩结束") : ui::tr("试玩失败");
    return result.passed ? ui::tr("发布完成") : ui::tr("发布失败");
}

} // namespace

void ImGuiEditorLayer::drawExampleSelection() {
    if (!buildFilterExamples_) {
        buildKeepExamples_.clear();
        return;
    }
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("指定保留")));
    if (ui::button(ui::tr("指定保留"))) {
        buildExampleError_.clear();
        try {
            buildExampleChoices_ = GameBuildJob::installedExamples(fs::u8path(installPath_));
        } catch (const std::exception&) {
            buildExampleChoices_.clear();
            buildExampleError_ = ui::tr("请检查引擎安装目录中的公共示例清单。");
        }
        ImGui::OpenPopup("##example-selection");
    }
    observeWidget("project.build.examples");
    if (ImGui::BeginPopup("##example-selection")) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetFontSize() * 23.F);
        ImGui::TextUnformatted(ui::tr("自动保留直接和间接引用。请勾选动态加载的示例。"));
        if (!buildExampleError_.empty()) ImGui::TextUnformatted(buildExampleError_.c_str());
        ImGui::PopTextWrapPos();
        ImGui::Separator();
        for (const auto& root : buildExampleChoices_) {
            const auto found = std::find(buildKeepExamples_.begin(), buildKeepExamples_.end(), root);
            bool pinned = found != buildKeepExamples_.end();
            ImGui::PushID(root.c_str());
            if (ImGui::Checkbox("##keep", &pinned)) {
                if (pinned) buildKeepExamples_.push_back(root);
                else buildKeepExamples_.erase(found);
            }
            observeWidget("project.build.keep." + root);
            ImGui::SameLine();
            ImGui::TextUnformatted(root.c_str());
            ImGui::PopID();
        }
        ImGui::Separator();
        if (ui::button(ui::tr("完成"))) ImGui::CloseCurrentPopup();
        observeWidget("project.build.examples.done");
        ImGui::EndPopup();
    }
    if (!buildKeepExamples_.empty()) {
        ui::nextToolbarItem(ui::buttonWidth("999"));
        ImGui::Text("%zu", buildKeepExamples_.size());
    }
}

void ImGuiEditorLayer::drawBuildPanel(PanelContext& panelContext) {
    if (!ImGui::Begin(ui::tr("发布项目###build"), workspace_.open("build"))) {
        ImGui::End();
        return;
    }
    const bool running = session_->building();
    // Actions may replace the session's result while this panel is drawing.
    const auto result = session_->buildResult();
    const auto& package = result.receipt;
    const bool hasResult = !running && !result.message.empty();
    const auto theme = ui::ThemeTokens::dark();
    const auto next = [](const char* label) { ui::nextToolbarItem(ui::buttonWidth(label)); };
    if (running) {
        const auto status = session_->buildStatus();
        if (status.stage == "playing") {
            if (ui::button(ui::tr("结束试玩"))) session_->edit("project.build.stop");
            observeWidget("project.build.stop");
            next(stageTitle(status.stage));
        } else if (status.canCancel) {
            if (ui::button(ui::tr("取消任务"))) session_->edit("project.build.cancel");
            observeWidget("project.build.cancel");
            next(stageTitle(status.stage));
        }
        drawStages(status, result.action);
        ImGui::Spacing();
    } else {
        ui::ButtonOptions start;
        start.variant = ui::ButtonVariant::Primary;
        const bool otherChanges = session_->documents().dirtyExcept(session_->context().documentId());
        start.disabled = !panelContext.view().isProject() || session_->playing() || otherChanges ||
                         installPath_.empty() || outputPath_.empty();
        start.tooltip = ui::tr(otherChanges ? "请先保存其他场景。" : session_->playing() ? "请先停止预览。" :
            "需要可编辑项目、Release 引擎安装目录和发布输出目录。");
        if (ui::button(ui::tr("发布 Windows 游戏"), start) &&
            session_->edit("project.build", {{"install", installPath_}, {"output", outputPath_},
                {"replace", buildReplace_}, {"archive", buildArchive_}, {"testLaunch", buildTestLaunch_},
                {"filterExamples", buildFilterExamples_}, {"keepExamples", buildKeepExamples_}}))
            buildReplace_ = false;
        observeWidget("project.build");
        const auto option = [&](const char* title, bool& value, const char* id, const char* help) {
            ui::nextToolbarItem(ui::buttonWidth(title) + ImGui::GetFrameHeight());
            ImGui::Checkbox(title, &value);
            observeWidget(id);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
        };
        option(ui::tr("便携 ZIP"), buildArchive_, "project.build.archive",
               ui::tr("在同级目录生成 ZIP，解压读回后再提交。"));
        option(ui::tr("启动自检"), buildTestLaunch_, "project.build.test-launch",
               ui::tr("使用独立存档启动随包程序，检查脚本和画面。"));
        option(ui::tr("覆盖已有发布包"), buildReplace_, "project.build.replace",
               ui::tr("仅替换同一项目且清单完整的发行包。"));
        option(ui::tr("筛选公共示例"), buildFilterExamples_, "project.build.filter-examples",
               ui::tr("保留项目和共享资源。脚本动态拼接的示例路径需要手动保留。"));
        drawExampleSelection();
        if (otherChanges)
            ui::statusText(ui::tr("请先保存其他关卡的修改，再发布项目。"), ui::StatusKind::Warning);
    }
    if (hasResult) {
        const auto color = result.passed ? theme.accent : (result.cancelled ? theme.muted : theme.error);
        ImGui::TextColored(color, "%s   %.1f s", resultTitle(result), result.milliseconds / 1000.);
        next(result.passed ? ui::tr("试玩发行包") : ui::tr("复核文件"));
        const bool sameProject = package.available() && panelContext.view().isProject() &&
                                 package.projectId == session_->context().project().id;
        const auto reveal = [&](const char* title, const char* id, const fs::path& path) {
            ui::ButtonOptions options;
            options.disabled = path.empty();
            if (options.disabled) options.tooltip = ui::tr("本次发布未生成此文件。");
            if (ui::button(title, options)) session_->edit("path.reveal", {{"path", path.u8string()}});
            observeWidget(id);
        };
        if (sameProject) {
            if (result.passed) {
                if (ui::button(ui::tr("试玩发行包"))) session_->edit("project.build.play");
                observeWidget("project.build.play");
                next(ui::tr("复核文件"));
            }
            if (ui::button(ui::tr("复核文件"))) session_->edit("project.build.verify");
            observeWidget("project.build.verify");
            next(ui::tr("打开发布目录"));
        }
        if (result.passed || package.available()) {
            reveal(ui::tr("打开发布目录"), "project.build.reveal", result.outputDirectory);
            if (package.archiveBytes) {
                next(ui::tr("定位 ZIP"));
                reveal(ui::tr("定位 ZIP"), "project.build.zip", fs::u8path(result.outputDirectory.u8string() + ".zip"));
            }
            if (package.previewFrames) {
                next(ui::tr("定位自检截图"));
                reveal(ui::tr("定位自检截图"), "project.build.preview", result.outputDirectory / "captures/publish-preview.png");
            }
            next(ui::tr("查看发布日志"));
        }
        reveal(ui::tr("查看发布日志"), "project.build.log", result.logFile);
    }
    const auto drawInstall = [&] {
        const auto before = installPath_;
        drawPathInput(ui::tr("引擎安装目录"), installPath_, "install", true);
        if (before != installPath_) buildKeepExamples_.clear();
    };
    const auto drawOutput = [&] {
        const auto before = outputPath_;
        drawPathInput(ui::tr("发布输出目录"), outputPath_, "output", true);
        if (before != outputPath_) buildReplace_ = false;
        if (outputPath_.empty()) ImGui::TextDisabled("%s", ui::tr("请选择空目录或已有的本项目发布包。"));
    };
    const bool hasPreview = hasResult && result.passed && package.previewFrames && buildPreview_;
    const auto drawPreview = [&] {
        ui::PreviewImage::Load load;
        if (!buildPreview_->current(package.previewSha256)) {
            load = [path = result.outputDirectory / "captures/publish-preview.png",
                    width = package.previewWidth, height = package.previewHeight] {
                auto image = decodeImageFile(path);
                if (image.width != width || image.height != height)
                    throw std::runtime_error("Preview dimensions differ from the launch receipt");
                return ui::PreviewImage::Source{width, height, convertImageToRgba8(std::move(image)).pixels};
            };
        }
        const auto state = buildPreview_->request(package.previewSha256, std::move(load));
        const ImVec2 bounds{std::min(160.F * dpi_, ImGui::GetContentRegionAvail().x), 90.F * dpi_};
        if (state == ui::PreviewImage::State::Ready) {
            buildPreview_->draw(bounds);
            observeWidget("project.build.thumbnail");
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                buildPreview_->draw({480.F * dpi_, 270.F * dpi_});
                ImGui::EndTooltip();
            }
        } else {
            const bool failed = state == ui::PreviewImage::State::Failed;
            ui::previewPlaceholder(failed ? ui::tr("自检截图不可用") : ui::tr("读取自检截图"), bounds);
        }
    };
    const bool inlinePreview = hasPreview && ImGui::GetContentRegionAvail().x >= 780.F * dpi_;
    { ui::ScopedDisabled locked(running, ui::tr("请等待发布任务结束。"));
    if (ImGui::GetContentRegionAvail().x >= 560.F * dpi_ &&
        ImGui::BeginTable(inlinePreview ? "publish-paths-preview" : "publish-paths", inlinePreview ? 3 : 2,
                          ImGuiTableFlags_SizingStretchSame)) {
        if (inlinePreview) {
            ImGui::TableSetupColumn("##install", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##output", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##image", ImGuiTableColumnFlags_WidthFixed, 160.F * dpi_);
        }
        ImGui::TableNextColumn();
        drawInstall();
        ImGui::TableNextColumn();
        drawOutput();
        if (inlinePreview) {
            ImGui::TableNextColumn();
            drawPreview();
        }
        ImGui::EndTable();
    } else {
        drawInstall();
        drawOutput();
    }
    }
    if (!hasResult && buildArchive_ && !outputPath_.empty())
        ImGui::TextWrapped("ZIP   %s.zip", outputPath_.c_str());
    if (hasResult) {
        ImGui::Separator();
        if (package.available()) {
            ImGui::TextWrapped(ui::tr("%s   %llu 项   %.2f MiB"), package.entry.c_str(),
                        static_cast<unsigned long long>(package.files), static_cast<double>(package.bytes) / 1048576.);
            if (package.archiveBytes) {
                next("ZIP   100.00 MiB");
                ImGui::Text("ZIP   %.2f MiB", static_cast<double>(package.archiveBytes) / 1048576.);
            }
            if (package.previewFrames) {
                next("Player   1920 x 1080   4");
                ImGui::Text(ui::tr("Player   %u x %u   %u 帧"), package.previewWidth, package.previewHeight,
                            package.previewFrames);
            }
            const auto& examples = package.examples;
            if (examples.filtered) {
                ImGui::TextWrapped(ui::tr("已省略 %llu 个示例，共 %llu 项，%.2f MiB"),
                    static_cast<unsigned long long>(examples.omitted.size()),
                    static_cast<unsigned long long>(examples.omittedFiles),
                    static_cast<double>(examples.omittedBytes) / 1048576.);
                const bool expanded = ImGui::TreeNode(ui::tr("公共示例明细"));
                observeWidget("project.build.examples.detail");
                if (expanded) {
                    for (const auto& name : examples.pinned) ImGui::TextWrapped(ui::tr("指定保留   %s"), name.c_str());
                    for (const auto& name : examples.referenced) ImGui::TextWrapped(ui::tr("引用保留   %s"), name.c_str());
                    for (const auto& name : examples.omitted) ImGui::TextWrapped(ui::tr("省略   %s"), name.c_str());
                    ImGui::TreePop();
                }
            }
        }
        if (!result.passed && !result.cancelled) ImGui::TextWrapped("%s", result.message.c_str());
        if (hasPreview && !inlinePreview) drawPreview();
        ImGui::TextWrapped(ui::tr("本次发布目标：%s"), result.outputDirectory.u8string().c_str());
        if (package.available()) {
            ImGui::TextWrapped("SHA-256   %s", package.manifestSha256.c_str());
            if (!package.archiveSha256.empty()) ImGui::TextWrapped("ZIP   SHA-256   %s", package.archiveSha256.c_str());
        }
    }
    ImGui::End();
}

} // namespace azurerender
#endif
