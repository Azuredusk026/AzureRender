#pragma once
#include "extensions/EditorExtensions.hpp"

namespace azurerender {
// Product metadata lives at the application assembly boundary. Optional
// providers that are not linked never appear as available packages.
inline void describeEditorPackages(EditorPluginRegistry& catalog) {
    const EditorPackageInfo packages[] = {
        {"narrative", "叙事编辑器", "Narrative", "编写对白、分支和演出时间线。", "1.0.0"},
        {"ui-editor", "界面编辑器", "UI Editor", "在画布上编排控件、层级和样式。", "1.0.0"},
        {"unity-import", "Unity 导入器", "Unity Import", "检查并导入 Unity 项目资源。", "1.0.0"},
        {"animator-graph", "动画状态图", "Animator Graph", "编辑动画状态和过渡，预览参数变化。", "1.0.0"},
        {"audio-mixer", "音频混音器", "Audio Mixer", "调节总线音量并保存混音预设。", "1.0.0"},
        {"vfx-editor", "粒子特效编辑器", "VFX Editor", "调整粒子发射器并单独控制预览时间。", "1.0.0"},
        {"material-graph", "材质节点图", "Material Graph", "连接材质节点并查看着色器预览。", "1.0.0"},
        {"npr-study", "NPR 研究", "NPR Study", "按工程镜头比较角色渲染路径和逐阶段计时。", "1.0.0"}
    };
    for (const auto& package : packages)
        if (catalog.contains(package.id)) catalog.describe(package);
}
}
