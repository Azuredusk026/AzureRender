#pragma once

#include "editor/EditorSession.hpp"
#include "resources/ResourceLocator.hpp"
#include "ui/Toast.hpp"
#include <filesystem>
#include <optional>
#include <set>

namespace azurerender {

// UI-thread adapter. Only a completed write or a terminal task produces success.
class EditorNotifications {
    using Path = std::filesystem::path;
    struct Capture {
        Path path;
        std::filesystem::file_time_type before;
        double deadline;
    };
public:
    ui::ToastService toasts;

    void copyId(const std::string& id) {
        ImGui::SetClipboardText(id.c_str());
        const auto* actual = ImGui::GetClipboardText();
        if (!actual || id != actual) toasts.post("clipboard-error", ui::tr("复制失败，请检查剪贴板。"), ui::StatusKind::Error);
        else toasts.post("copied", std::string(ui::tr("已复制标识")) + "  " + id);
    }

    void saved(bool success, const std::string& diagnostic) {
        if (success) toasts.post("saved", ui::tr("场景已保存"));
        else toasts.post("save-error", std::string(ui::tr("保存失败")) + "  " + diagnostic, ui::StatusKind::Error);
    }

    void execute(EditorSession& session, EditorCommand command) {
        if (command == EditorCommand::Capture) {
            if (capture_) {
                toasts.post("pending", ui::tr("正在写入上一张截图，请稍候。"), ui::StatusKind::Info);
                return;
            }
            try {
                const auto path = ResourceLocator{}.captureDirectory() /
                    std::filesystem::u8path(session.captureLabel() + ".png");
                std::error_code error;
                const auto stamp = std::filesystem::last_write_time(path, error);
                if (error && error != std::errc::no_such_file_or_directory)
                    throw std::filesystem::filesystem_error("capture", path, error);
                if (session.execute(command))
                    capture_ = Capture{path, stamp, ImGui::GetTime() + 15.};
                else toasts.post("capture-error", session.lastError(), ui::StatusKind::Error);
            } catch (const std::exception& error) { toasts.post("capture-error", error.what(), ui::StatusKind::Error); }
            return;
        }
        const bool success = session.execute(command);
        if (command == EditorCommand::Save) saved(success, session.lastError());
        else if (!success) toasts.post("command-error", session.lastError(), ui::StatusKind::Error);
    }

    void pollCapture() {
        if (!capture_) return;
        std::error_code ec;
        const auto& path = capture_->path;
        const auto stamp = std::filesystem::last_write_time(path, ec);
        if (!ec && stamp != capture_->before && std::filesystem::file_size(path, ec) > 0 && !ec) {
            captured(path);
            capture_.reset();
        } else if (ImGui::GetTime() >= capture_->deadline) {
            toasts.post("capture-error", ui::tr("未检测到新截图，请检查输出目录。"), ui::StatusKind::Error);
            capture_.reset();
        }
    }

    void captured(const Path& path) {
        toasts.post("captured", std::string(ui::tr("截图已保存")) + "  " + path.filename().u8string(),
            ui::StatusKind::Success, ui::tr("打开目录"), [this, directory = path.parent_path().u8string()] {
                const auto open = ImGui::GetPlatformIO().Platform_OpenInShellFn;
                if (!open || !open(ImGui::GetCurrentContext(), directory.c_str()))
                    toasts.post("open-error", std::string(ui::tr("无法打开目录")) + "  " + directory, ui::StatusKind::Error);
            });
    }

    void tasks(const nlohmann::json& report) {
        // Task history is append-only. Keep only the earliest unfinished index.
        std::size_t firstRunning = report.size();
        for (auto i = cursor_; i < report.size(); ++i) {
            const auto& task = report[i];
            if (task.at("state") == "running") {
                firstRunning = std::min(firstRunning, i);
                continue;
            }
            if (i >= firstRunning && !reported_.insert(i).second) continue;
            if (i < firstRunning && reported_.erase(i)) continue;
            const auto& source = task.at("source").get_ref<const std::string&>();
            const bool exporting = source == "asset.export";
            if (!exporting && source.rfind("asset.import", 0) && source != "scene.import" &&
                source != "asset.reimport") continue;
            const bool failure = task.at("state") == "failed";
            const bool cancelled = task.at("state") == "cancelled";
            const auto* label = exporting
                ? (failure ? "资源导出失败" : cancelled ? "资源导出已取消" : "资源导出完成")
                : (failure ? "资源导入失败" : cancelled ? "资源导入已取消" : "资源导入完成");
            auto message = std::string(ui::tr(label));
            if (failure) message += "  " + task.at("diagnostic").get<std::string>();
            toasts.post(std::string(exporting ? "export" : "import") + (failure ? "-error" : ""),
                        std::move(message), failure ? ui::StatusKind::Error :
                        cancelled ? ui::StatusKind::Neutral : ui::StatusKind::Success);
        }
        cursor_ = firstRunning;
    }
private:
    std::optional<Capture> capture_;
    std::size_t cursor_ = 0;
    std::set<std::size_t> reported_;
};
}
