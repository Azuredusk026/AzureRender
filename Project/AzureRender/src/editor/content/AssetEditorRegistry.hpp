#pragma once
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace azurerender {
// 在 IEditorPlugin::install 中调用 context.assets.add。停用插件后，项目会重建注册表。
// type、componentType 和操作名使用稳定标识。label、createMenuLabel、openButtonLabel 使用本地化词条。
// 双击资产时，openOperation 接收 asset 标识。组件按钮调用同一操作，传入所属 node 标识。
// 可单独登记带点的 extensions。匹配忽略 ASCII 大小写，支持 .motion.json 等复合扩展名。
// 需要创建菜单时，同时提供 createMenuLabel、createOperation 和至少一个扩展名。
// 创建操作接收由首个扩展名生成的项目路径 destination，写入文件、完成索引并返回 asset 标识。
// 单面板插件自动获得焦点。多面板插件可指定 panelId，打开操作返回的 panelId 优先。
struct AssetEditorDescriptor {
    std::string type, label, openOperation;
    std::string createMenuLabel, createOperation;
    std::vector<std::string> extensions;
    std::string componentType, openButtonLabel;
    std::string panelId;
};

class AssetEditorRegistry {
public:
    void add(AssetEditorDescriptor);
    const auto& entries() const noexcept { return entries_; }
    const AssetEditorDescriptor* forComponent(const std::string& componentType) const;
    // source 用于匹配扩展名。独立资产标识始终原样传给编辑操作。
    const AssetEditorDescriptor* find(const std::string& type, const std::string& source = {}) const;
    nlohmann::json open(const std::string& type, const std::string& asset,
                        const std::string& source = {}) const;
    static AssetEditorRegistry builtins();
private:
    friend class EditorPlugins;
    std::map<std::string, AssetEditorDescriptor> entries_;
    std::map<std::string, std::string> extensions_;
};
}
