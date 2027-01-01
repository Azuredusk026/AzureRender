#pragma once

#include "editor/EditorSession.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "runtime/Level.hpp"
#include "runtime/Prefab.hpp"
#include <filesystem>
#include <string>

namespace azurerender {
namespace asset_creation {
namespace fs = std::filesystem;
using Json = nlohmann::json;

// A folder is always a project reference, including the mount root ("assets:/").
inline const char* unavailable(EditorSession& session, const std::string& folder) {
    const auto& context = session.context();
    if (!context.isProject()) return "请先打开项目，再创建资源。";
    if (session.playing() || session.building() || context.importing() || session.dropImporting() ||
        session.reimporting() || session.gizmo().active()) return "请等待当前操作结束。";
    const auto& project = context.project();
    const auto split = folder.find(":/");
    if (split == std::string::npos || !project.mounts.count(folder.substr(0, split)) ||
        folder.find('\\') != std::string::npos || folder.find('\0') != std::string::npos)
        return "资源路径无效。";
    try {
        const auto relative = fs::u8path(folder.substr(split + 2));
        for (const auto& part : relative)
            if (part == ".." || part == ".azure" || part == ".git") return "资源路径无效。";
        const auto path = project.resolve(folder.size() == split + 2 ? folder + "." : folder);
        const auto status = fs::status(path);
        if (!fs::is_directory(status) || (status.permissions() & fs::perms::owner_write) == fs::perms::none)
            return "请选择可写的项目目录。";
    } catch (const std::exception&) {
        return "请选择可写的项目目录。";
    }
    return nullptr;
}

inline bool occupied(const fs::path& path) {
    auto metadata = path;
    metadata += ".azmeta";
    return fs::exists(fs::symlink_status(path)) || fs::exists(fs::symlink_status(metadata));
}

inline std::string nextPath(const Project& project, const std::string& folder,
                            const std::string& stem, const std::string& extension) {
    const auto prefix = folder + (folder.back() == '/' ? "" : "/") + stem;
    for (unsigned i = 1; i <= 10000; ++i) {
        const auto reference = prefix + (i == 1 ? "" : std::to_string(i)) + extension;
        if (!occupied(project.resolve(reference))) return reference;
    }
    throw EditRejection("资源名称已被占用。");
}

// 只从类型标识提取文件名字符。菜单语言切换不会改变默认路径。
inline std::string newName(const std::string& type) {
    std::string stem = "New";
    bool capitalize = true;
    for (const char ch : type) {
        if (ch >= 'a' && ch <= 'z') stem += capitalize ? static_cast<char>(ch - 'a' + 'A') : ch;
        else if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) stem += ch;
        else { capitalize = true; continue; }
        capitalize = false;
    }
    return stem;
}

inline std::pair<std::string, std::string> createRegistered(
        EditorSession& session, const AssetEditorDescriptor& editor, const std::string& folder) {
    if (const auto* reason = unavailable(session, folder)) throw EditRejection(reason);
    if (editor.createOperation.empty() || editor.extensions.empty() ||
        !session.edits().registry().find(editor.createOperation))
        throw EditRejection("Editor operation unavailable");
    auto& context = session.context();
    const auto destination = nextPath(context.project(), folder, newName(editor.type), editor.extensions.front());
    Json parameters = {{"destination", destination}};
    if (editor.createOperation == "material.create") parameters["type"] = "azure.pbr";
    session.contentDirectories().cancelRefresh();
    const auto created = session.edit(editor.createOperation, parameters);
    if (!created) throw EditRejection(session.lastError());
    const auto id = created.value.at("asset").get<std::string>();
    const auto& records = context.assets().records();
    const auto record = records.find(id);
    if (record == records.end() || record->second.virtualPath != destination ||
        !fs::is_regular_file(record->second.path))
        throw EditRejection("资源路径无效。");
    return {id, destination};
}

inline std::string indexSource(EditorContext& context, const std::string& reference) {
    auto candidate = context.assets();
    candidate.refresh();
    auto id = candidate.idForPath(reference);
    context.assets() = std::move(candidate);
    return id;
}

// Level::save replaces an existing target. Publish its complete temporary file
// separately so that a competing creator cannot lose an existing document.
inline std::string publishLevel(EditorContext& context, const std::string& reference,
                                const fs::path& path, const Json& document) {
    const auto pending = path.parent_path() / (".level-" + newDocumentIdentity() + ".tmp");
    Level::parse(document, context.assets()).save(pending);
    std::error_code ignored;
    bool published = false;
    try {
        fs::create_hard_link(pending, path, ignored);
        if (ignored) fs::copy_file(pending, path, fs::copy_options::none);
        published = true;
        auto id = indexSource(context, reference);
        fs::remove(pending, ignored);
        return id;
    } catch (...) {
        if (published) {
            fs::remove(path, ignored);
            auto metadata = path;
            metadata += ".azmeta";
            fs::remove(metadata, ignored);
        }
        fs::remove(pending, ignored);
        throw;
    }
}

inline Json create(EditorSession& session, EditorContext& context, const std::string& reference, bool prefab) {
    const auto slash = reference.rfind('/');
    if (slash == std::string::npos || reference.find('\0') != std::string::npos ||
        reference.find('\\') != std::string::npos) throw EditRejection("资源路径无效。");
    if (const auto* reason = unavailable(session, reference.substr(0, slash + 1)))
        throw EditRejection(reason);
    const auto path = context.project().resolve(reference);
    if (path.extension() != (prefab ? ".azureprefab" : ".azurelevel")) throw EditRejection("资源路径无效。");
    if (occupied(path)) throw EditRejection("资源名称已被占用。");
    session.contentDirectories().cancelRefresh();
    const auto name = path.stem().u8string();
    Json document = {{"schemaVersion", 1}, {"id", name}, {"nodes", Json::array()},
                     {"resources", Json::array()}, {"lights", Json::array()}};
    if (!prefab) {
        document["sceneType"] = "sample";
        return {{"asset", publishLevel(context, reference, path, document)}};
    }
    // A prefab needs a selectable root so that placing it always creates an object.
    document["nodes"].push_back(canonicalPrefabNode({{"id", "root"}, {"name", name}}));
    auto& content = session.content();
    const auto plan = content.plan({{"operation", "prefab.write"}, {"create", true},
                                    {"destination", reference}, {"document", document}});
    const auto transaction = content.apply(plan.at("id").get<std::string>());
    try {
        return {{"asset", indexSource(context, reference)}, {"transaction", transaction}};
    } catch (...) {
        content.undo();
        throw;
    }
}
}

inline void registerAssetCreation(EditorSession& session) {
    auto& registry = session.edits().registry();
    const auto add = [&](const char* command, bool prefab) {
        if (registry.find(command)) return;
        const auto schema = editor_commands::schema({{"destination", {{"type", "string"}}}}, {"destination"});
        registry.add({command, 1, schema, false, false, true},
            [&session, prefab](EditorContext& context, const nlohmann::json& args) {
                return asset_creation::create(session, context, args.at("destination").get<std::string>(), prefab);
            });
    };
    add("level.create", false);
    add("prefab.create-empty", true);
}
}
