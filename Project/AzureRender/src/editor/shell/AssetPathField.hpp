#pragma once

#include "editor/EditorSession.hpp"
#include "editor/shell/EditorNotifications.hpp"
#include "ui/FileName.hpp"
#include "ui/PathField.hpp"
#include <filesystem>

namespace azurerender::studio {

inline std::string initialFolder(const Project& project) {
    if (project.mounts.empty()) return {};
    return (project.mounts.count("assets") ? "assets" : project.mounts.begin()->first) + std::string(":/");
}

// Resolve links before checking containment. A sibling with a common prefix is not a mount.
inline std::string mountedFolder(const Project& project, const std::filesystem::path& chosen) {
    namespace fs = std::filesystem;
    std::error_code error;
    const auto selected = fs::canonical(chosen, error);
    if (error || !fs::is_directory(selected, error)) return {};
    for (const auto& [name, root] : project.mounts) {
        const auto canonical = fs::canonical(root, error);
        if (error) continue;
        const auto relative = selected.lexically_relative(canonical);
        if (relative.empty() || relative.is_absolute() || *relative.begin() == "..") continue;
        if (relative == ".") return name + ":/";
        for (const auto& part : relative) if (!ui::safeFileName(part.u8string())) return {};
        return name + ":/" + relative.generic_u8string() + "/";
    }
    return {};
}

template<class Observe>
void folderField(EditorSession& session, EditorNotifications& notifications, std::string& folder,
                 const std::string& purpose, const Observe& observe, const std::string& fieldId) {
    const auto* label = ui::tr("项目资源目录");
    if (!ui::pathField(label, folder, purpose, observe, fieldId)) return;
    const auto result = session.edit("path.choose", {{"purpose", purpose}, {"title", label}, {"directory", true}});
    if (!result || result.value.value("cancelled", true)) return;
    const auto candidate = mountedFolder(session.context().project(),
        std::filesystem::u8path(result.value.at("path").get<std::string>()));
    if (candidate.empty()) {
        const auto* message = ui::tr("请选择当前项目的资源目录或其子目录。已保留原位置。");
        notifications.toasts.post("folder-error", message, ui::StatusKind::Warning);
        return;
    }
    folder = candidate;
}

template<class Observe>
bool nameField(std::string& name, const std::string& extension, const std::string& purpose,
               const Observe& observe, const std::string& widget) {
    ImGui::PushID(purpose.c_str());
    ImGui::TextUnformatted(ui::tr("文件名称"));
    ImGui::SetNextItemWidth(-1.F);
    ui::inputText("##filename", name);
    observe(widget);
    const bool valid = ui::safeFileName(name, extension);
    if (!valid) {
        ImGui::TextWrapped("%s %s", ui::tr("请输入有效的文件名，不含路径。请保留扩展名。"), extension.c_str());
        observe(purpose + ".invalid");
    }
    ImGui::PopID();
    return valid;
}

} // namespace azurerender::studio
