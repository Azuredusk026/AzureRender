#include "ProjectCenterController.hpp"
#include "ProjectMessages.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <chrono>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
const char* historyFailure(const std::exception& error) {
    RuntimeDiagnostics::instance().warning("editor.recent", error.what());
    return "无法更新最近项目。请检查配置目录的写入权限。";
}
}

ProjectCenterController::ProjectCenterController(std::filesystem::path history) : service_(std::move(history)) {
    refreshRecent();
}

void ProjectCenterController::refreshRecent(bool notify) {
    if (busy()) return;
    dismissFeedback();
    try {
        recent_ = service_.recent();
        if (notify) notice_ = "已刷新最近项目。";
    } catch (const std::exception& error) {
        diagnostic_ = historyFailure(error);
    }
}

void ProjectCenterController::forget(const std::string& path) {
    if (busy()) return;
    dismissFeedback();
    try {
        service_.forget(path);
        refreshRecent();
        notice_ = "已移除记录，项目文件保持不变。";
    } catch (const std::exception& error) {
        diagnostic_ = historyFailure(error);
    }
}

void ProjectCenterController::clearUnavailable() {
    if (busy()) return;
    dismissFeedback();
    try {
        const auto removed = service_.clearUnavailable();
        refreshRecent();
        notice_ = removed ? "已清除失效记录，项目文件保持不变。" : "最近项目均可用。";
    } catch (const std::exception& error) {
        diagnostic_ = historyFailure(error);
    }
}

void ProjectCenterController::open(std::filesystem::path path) {
    if (busy()) throw std::logic_error("A project task is already running");
    dismissFeedback();
    operation_ = "正在校验并加载项目";
    state_ = ApplicationState::ProjectLoading;
    task_ = std::async(std::launch::async, [this, path = std::move(path)] { return service_.open(path); });
}

void ProjectCenterController::create(std::string kind, std::filesystem::path destination, std::string name) {
    if (busy()) throw std::logic_error("A project task is already running");
    dismissFeedback();
    operation_ = "正在创建模板并校验项目";
    state_ = ApplicationState::ProjectLoading;
    task_ = std::async(std::launch::async, [this, kind = std::move(kind), destination = std::move(destination),
                                           name = std::move(name)] { return service_.create(kind, destination, name); });
}

void ProjectCenterController::poll() {
    if (!task_.valid() || task_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        ready_ = task_.get();
    } catch (const std::exception& error) {
        ready_.reset();
        state_ = ApplicationState::ProjectCenter;
        refreshRecent();
        RuntimeDiagnostics::instance().warning("editor.project", error.what());
        diagnostic_ = projectMessage(error.what());
        return;
    }
    // A read-only history file must not strand an already opened project.
    try { service_.remember(ready_->project()); }
    catch (const std::exception& error) { historyFailure(error); }
    state_ = ApplicationState::Editor;
}

std::shared_ptr<EditorContext> ProjectCenterController::takeReady() {
    return std::exchange(ready_, {});
}

} // namespace azurerender
