#include "UnityImportJob.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "foundation/Environment.hpp"
#include "platform/WindowsProcess.hpp"
#include "resources/ResourceLocator.hpp"
#include <chrono>
#include <stdexcept>

namespace azurerender::unity_import {
namespace fs = std::filesystem;
namespace {
void checkTarget(const fs::path& source, const fs::path& target) {
    if (!target.is_absolute() || target.filename().empty() || fs::exists(target) ||
        !fs::is_directory(target.parent_path()))
        throw std::invalid_argument("请选择已有目录中的新工程路径");
    for (auto p = fs::canonical(target.parent_path()); ; p = p.parent_path()) {
        if (fs::equivalent(source, p)) throw std::invalid_argument("目标目录必须在 Unity 工程外");
        if (p == p.root_path()) break;
    }
}
}

ImportJob::ImportJob(const fs::path& source, const Json& options) {
    const bool scan = options.empty();
    std::vector<std::string> args{"-B", "-X", "utf8", "-u", "wizard.py",
                                  scan ? "scan" : "compile", source.u8string()};
    if (!scan) {
        destination_ = fs::u8path(options.at("target").get<std::string>()).lexically_normal();
        checkTarget(source, destination_);
        const auto folder = destination_.parent_path() / (".azure-unity-" + newDocumentIdentity());
        args.push_back(options.at("scene").get<std::string>());
        args.push_back((folder / "project").u8string());
        if (options.value("strict", false)) args.push_back("--strict");
        if (options.value("preserve", false)) args.push_back("--preserve-unity-properties");
        args.insert(args.end(), {"--clip-workers", std::to_string(options.value("workers", 1))});
        for (const auto& [key, flag] : {std::pair{"profiles","--material-profiles"},
                                       std::pair{"runtime","--runtime-config"}}) {
            const auto value = options.value(key, "");
            if (!value.empty()) args.insert(args.end(), {flag, value});
        }
        if (!fs::create_directory(folder)) throw std::runtime_error("无法独占导入暂存目录");
        staging_ = folder;
    }
    try {
        result_ = std::async(std::launch::async, &ImportJob::run, this, std::move(args));
    } catch (...) {
        cleanup();
        throw;
    }
}

ImportJob::~ImportJob() {
    cancel();
    if (result_.valid()) result_.wait();
    cleanup();
}

void ImportJob::cleanup() noexcept {
    if (staging_.empty()) return;
    std::error_code error;
    fs::remove_all(staging_, error);
}

bool ImportJob::ready() const {
    return result_.valid() && result_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void ImportJob::record(std::string line) {
    const std::lock_guard<std::mutex> guard(mutex_);
    if (log_.size() == 128) log_.pop_front();
    log_.push_back(std::move(line));
}

std::deque<std::string> ImportJob::log() const {
    const std::lock_guard<std::mutex> guard(mutex_);
    return log_;
}

Json ImportJob::run(const std::vector<std::string>& args) {
#ifdef _WIN32
    const auto install = ResourceLocator().installationRoot();
    const auto compiler = install.empty() ? fs::u8path(AZURE_UNITY_COMPILER) :
        install / "share/AzureRender/tools/importers/unity";
    const auto python = environmentPath("AZURERENDER_UNITY_PYTHON").value_or(fs::u8path(AZURE_UNITY_PYTHON));
    if (!python.is_absolute() || !fs::is_regular_file(python))
        throw std::runtime_error("请将 AZURERENDER_UNITY_PYTHON 设为 Python 解释器的绝对路径");
    if (!fs::is_regular_file(compiler / "wizard.py"))
        throw std::runtime_error("找不到 Unity 导入工具，请检查编辑器安装目录");
    WindowsProcess child(python, args, compiler, WindowsProcess::Streams::MergedOutput);
    std::string pending;
    Json result;
    char buffer[16384];
    bool ended = false;
    for (;;) {
        if (cancelled_) {
            child.stop();
            return nullptr;
        }
        const auto count = child.readAvailable(buffer, sizeof(buffer));
        if (!count && !ended) {
            ended = child.exited(15);
            continue;
        }
        if (!count && pending.empty()) break;
        pending.append(buffer, count);
        if (!count) pending.push_back('\n');
        if (pending.size() > 16 * 1024 * 1024) throw std::runtime_error("导入器响应超过 16 MiB");
        for (auto newline = pending.find('\n'); newline != std::string::npos; newline = pending.find('\n')) {
            auto line = pending.substr(0, newline);
            pending.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            auto item = Json::parse(line, nullptr, false);
            if (!item.is_object()) {
                record(std::move(line));
                continue;
            }
            if (item.contains("progress")) fraction_ = item.at("progress").get<float>();
            if (item.contains("message")) record(item.at("message").get<std::string>());
            if (item.contains("result")) result = std::move(item.at("result"));
        }
    }
    if (child.exitCode() || !result.is_object()) {
        const auto lines = log();
        throw std::runtime_error(lines.empty() ? "Unity 导入器意外退出" : lines.back());
    }
    return result;
#else
    throw std::runtime_error("Unity 导入向导需要 Windows 子进程服务");
#endif
}

Json ImportJob::finish() {
    auto result = result_.get();
    if (cancelled_) return nullptr;
    if (!staging_.empty()) {
        const auto project = staging_ / "project";
        if (!fs::is_regular_file(project / "project.azureproject") ||
            !fs::is_regular_file(project / "unity-import.json") || fs::exists(destination_))
            throw std::runtime_error("导出清单缺失或目标目录已存在");
        result["project"] = (destination_ / "project.azureproject").u8string();
        fs::rename(project, destination_);
    }
    return result;
}
}
