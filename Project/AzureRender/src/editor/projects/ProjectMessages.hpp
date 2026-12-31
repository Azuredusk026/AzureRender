#pragma once
#include <string_view>

namespace azurerender {

// Stable user-facing text. Technical details remain in startup logs and command diagnostics.
inline const char* projectMessage(std::string_view error) {
    const auto has = [error](std::string_view text) { return error.find(text) != error.npos; };
    if (has("Cannot open project") || has("No such file") || has("cannot find the file"))
        return "找不到项目文档或无法读取。请重新选择 .azureproject 文件。";
    if (has("Incompatible engine") || has("Unsupported project schemaVersion"))
        return "项目版本不兼容。请使用创建此项目的引擎版本打开。";
    if (has("destination already exists") || has("directory must be empty"))
        return "此位置已有同名项目或文件夹。请更换名称或选择其他父目录。";
    if (has("Mount directory") || has("startup scene") || has("startup level"))
        return "项目资源不完整。请检查资源目录和启动场景。";
    if (has("json.exception") || has("Select a .azureproject"))
        return "项目文档格式不正确。请检查文件内容或从备份恢复。";
    if (has("template")) return "无法加载项目模板。请检查安装目录中的模板文件，仍可打开已有项目。";
    if (has("Finish the active task")) return "请先完成当前任务，再切换项目。";
    if (has("Project creation cancelled")) return "已取消创建项目。";
    return "无法加载项目。请检查项目文件和访问权限，详情见启动日志。";
}

} // namespace azurerender
