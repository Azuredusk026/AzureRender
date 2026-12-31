#pragma once

#include "editor/shell/EditorNotifications.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/Prefab.hpp"
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {

// The clipboard owns the authored values. No live node, selection index or file
// is used as the source of a later paste.
class HierarchyClipboard {
    using Json = nlohmann::json;
    using IdMap = std::map<std::string, std::string>;
    struct Snapshot {
        std::string document;
        std::set<std::string> selection, externalReferences;
        std::vector<std::string> roots, componentOrder;
        std::vector<SceneNode> nodes;
        std::vector<SceneResource> resources;
        std::vector<SceneLight> lights;
        std::map<std::string, Json> components;
    };
public:
    void bind(EditorSession& session) {
        auto& registry = session.edits().registry();
        if (registry.find("node.copy")) return;
        registry.add({"node.copy", 1, {{"type", "object"}}, false, false, false},
            [data = data_](EditorContext& context, const Json&) -> Json {
                *data = capture(context);
                return {{"count", data->nodes.size()}, {"roots", data->roots}};
            });
        // Each document has its own registry. The transaction candidate itself
        // has a fresh document identity, so bind to the owner here.
        registry.add({"node.paste", 1, {{"type", "object"}, {"properties", {{"parent", {{"type", "string"}}}}}},
                      true, true, true},
            [data = data_, document = session.context().documentId()](EditorContext& context, const Json& args) {
                if (data->document != document || data->nodes.empty())
                    throw EditRejection(ui::tr("请先复制当前场景中的对象。"));
                return insert(context, *data, args);
            });
    }

    bool hasData(const EditorSession& session) const {
        return data_->document == session.context().documentId() && !data_->nodes.empty();
    }

    void copy(EditorSession& session, EditorNotifications& notifications) {
        if (session.edit("node.copy")) {
            notifications.toasts.post("node-copy", std::string(ui::tr("已复制对象")) + "  " +
                                       std::to_string(data_->nodes.size()));
        } else notifications.toasts.post("node-copy-error",
            std::string(ui::tr("复制对象失败")) + "  " + session.lastError(), ui::StatusKind::Error);
    }

    void paste(EditorSession& session, EditorNotifications& notifications) {
        pasteSelection(session, notifications, Json::object());
    }

    void pasteTo(EditorSession& session, EditorNotifications& notifications, const std::string& parent) {
        pasteSelection(session, notifications, {{"parent", parent}});
    }

private:
    std::shared_ptr<Snapshot> data_ = std::make_shared<Snapshot>();

    void pasteSelection(EditorSession& session, EditorNotifications& notifications, const Json& args) {
        if (session.edit("node.paste", args)) {
            session.references().cancel();
            session.selection().requestReveal();
            notifications.toasts.post("node-paste", std::string(ui::tr("已粘贴对象")) + "  " +
                                       std::to_string(data_->nodes.size()));
        } else notifications.toasts.post("node-paste-error",
            std::string(ui::tr("粘贴对象失败")) + "  " + session.lastError(), ui::StatusKind::Error);
    }

    static std::set<std::string> selected(const EditorContext& context) {
        std::set<std::string> ids;
        for (auto index : context.selectedNodes()) ids.insert(context.scene().nodes.at(index).id);
        return ids;
    }

    static Snapshot capture(const EditorContext& context) {
        Snapshot result;
        result.document = context.documentId();
        result.selection = selected(context);
        if (result.selection.empty()) throw EditRejection(ui::tr("请先选择要复制的对象。"));
        const auto& scene = context.scene();
        std::map<std::string, std::vector<std::string>> children;
        for (const auto& node : scene.nodes) children[node.parentId].push_back(node.id);
        auto included = result.selection;
        std::vector<std::string> queue(included.begin(), included.end());
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const auto entry = children.find(queue[i]);
            if (entry == children.end()) continue;
            for (const auto& id : entry->second) if (included.insert(id).second) queue.push_back(id);
        }

        const auto& registry = runtimeComponentRegistry();
        std::set<std::string> models, visiting, ordered{"azure.transform", "azure.renderable"};
        const auto order = [&](const auto& self, const std::string& type) -> void {
            if (ordered.count(type)) return;
            if (!visiting.insert(type).second) throw EditRejection(ui::tr("无法还原组件依赖。"));
            const auto description = registry.describe(type);
            for (const auto& dependency : description.at("requires"))
                self(self, dependency.get_ref<const std::string&>());
            visiting.erase(type);
            ordered.insert(type);
            result.componentOrder.push_back(type);
        };
        auto components = context.runtimeComponents();
        for (const auto& node : scene.nodes) {
            if (!included.count(node.id)) continue;
            if (!included.count(node.parentId)) result.roots.push_back(node.id);
            result.nodes.push_back(node);
            if (!node.resourceId.empty()) models.insert(node.resourceId);
            // Transform and visibility are already part of SceneNode. Normalize
            // older component versions before restoring their reflected fields.
            auto& parts = components.at(node.id);
            parts.erase("azure.transform");
            parts.erase("azure.renderable");
            if (parts.empty()) continue;
            auto object = canonicalPrefabNode({{"id", node.id}, {"components", std::move(parts)}});
            for (const auto& part : object.at("components").items()) {
                order(order, part.key());
                const auto& fields = part.value().at("data");
                for (const auto& field : registry.metadata().type(part.key()).properties) {
                    if (field.reference != "node" || !fields.contains(field.name)) continue;
                    const auto& ref = fields.at(field.name).get_ref<const std::string&>();
                    if (!ref.empty() && !included.count(ref)) result.externalReferences.insert(ref);
                }
            }
            result.components.emplace(node.id, std::move(object));
        }
        for (const auto& light : scene.lights) if (included.count(light.nodeId)) result.lights.push_back(light);
        for (const auto& model : scene.resources) if (models.erase(model.id)) result.resources.push_back(model);
        if (!models.empty()) throw EditRejection(std::string(ui::tr("无法还原模型资源")) + "  " + *models.begin());
        return result;
    }

    static IdMap restoreResources(SceneDocument& scene, const Snapshot& data) {
        IdMap ids;
        for (auto model : data.resources) {
            // Multiple resources may intentionally bind the same model.
            const auto original = std::find_if(scene.resources.begin(), scene.resources.end(), [&](const auto& value) {
                return value.id == model.id && value.path == model.path && value.type == model.type;
            });
            if (original != scene.resources.end() && model.id.find(':') == std::string::npos) {
                ids.emplace(model.id, model.id);
                continue;
            }
            // A detached node must not rely on its original prefab namespace.
            const auto existing = std::find_if(scene.resources.begin(), scene.resources.end(), [&](const auto& value) {
                return value.id.find(':') == std::string::npos && value.path == model.path && value.type == model.type;
            });
            if (existing != scene.resources.end()) ids.emplace(model.id, existing->id);
            else {
                const auto id = "resource-" + newDocumentIdentity();
                ids.emplace(model.id, id);
                model.id = id;
                scene.resources.push_back(std::move(model));
            }
        }
        return ids;
    }

    static Json insert(EditorContext& context, const Snapshot& data, const Json& args) {
        auto& scene = context.scene();
        const bool siblings = !args.contains("parent") && selected(context) == data.selection;
        const auto parent = args.value("parent", context.selectedNode() ? context.selectedNode()->id : std::string{});
        std::set<std::string> existing;
        for (const auto& node : scene.nodes) existing.insert(node.id);
        if (!parent.empty() && !existing.count(parent)) throw EditRejection(ui::tr("粘贴目标已不存在。"));
        for (const auto& ref : data.externalReferences) if (!existing.count(ref))
            throw EditRejection(std::string(ui::tr("引用的对象已不存在")) + "  " + ref);

        IdMap ids;
        for (const auto& node : data.nodes) ids.emplace(node.id, "node-" + newDocumentIdentity());
        const auto models = restoreResources(scene, data);
        std::vector<std::size_t> selection;
        std::vector<std::string> roots;
        auto components = data.components;
        const auto first = scene.nodes.size();
        bool hasMaterials = false;
        for (auto node : data.nodes) {
            const auto source = node.id;
            node.id = ids.at(source);
            node.prefabSource.clear();
            node.instanceOf.clear();
            if (ids.count(node.parentId)) node.parentId = ids.at(node.parentId);
            else {
                if (!siblings) node.parentId = parent;
                else if (!existing.count(node.parentId)) node.parentId.clear();
                selection.push_back(scene.nodes.size());
                roots.push_back(node.id);
            }
            if (!node.resourceId.empty()) node.resourceId = models.at(node.resourceId);
            if (!node.materialSlots.empty()) hasMaterials = true;
            const auto object = components.find(source);
            if (object != components.end()) {
                remapPrefabReferences(object->second, ids);
                node.renderComponents = runtimeComponentRegistry().projectRenderComponents(object->second.at("components"));
            }
            scene.nodes.push_back(std::move(node));
        }
        for (auto light : data.lights) {
            light.id = "light-" + newDocumentIdentity();
            light.nodeId = ids.at(light.nodeId);
            scene.lights.push_back(std::move(light));
        }
        // Install only after all targets exist, including forward references.
        // Every operation here is on the single transaction candidate.
        for (std::size_t i = 0; i < data.nodes.size(); ++i) {
            const auto object = components.find(data.nodes[i].id);
            if (object == components.end()) continue;
            context.selectNodes({first + i});
            const auto& parts = object->second.at("components");
            for (const auto& type : data.componentOrder) {
                if (!parts.contains(type)) continue;
                context.addGameplayComponent(type);
                const auto defaults = context.componentData(scene.nodes[first + i].id, type);
                auto fields = parts.at(type).at("data");
                for (const auto& field : defaults.items())
                    if (fields.contains(field.key()) && fields.at(field.key()) == field.value()) fields.erase(field.key());
                if (!fields.empty()) context.setComponentFields(type, fields);
            }
        }
        if (hasMaterials && context.isProject()) context.refreshMaterialBindings();
        context.selectNodes(std::move(selection));
        return {{"count", data.nodes.size()}, {"roots", roots}, {"nodeMap", ids}};
    }
};

} // namespace azurerender
