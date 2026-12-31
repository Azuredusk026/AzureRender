# Unity 公共运行库

本目录保存 Unity 导入工程使用的 Lua 源码。
[界面发布器](../../../../tools/importers/unity/unity_ui_actions.py)根据画布配置组合脚本。
[入口发布器](../../../../tools/importers/unity/unity_entry.py)装配启动流程和共享进度。
发布资产使用连字符文件名，脚本库清单记录实际加载顺序。

`unity_controls.lua` 是画布输入入口。其余 `unity_*.lua` 提供界面逻辑。
`runtime_*.lua` 实现由数据启用的运行期服务。
`lighting_cycle.lua` 是照明切换模板。
[照明发布器](../../../../tools/importers/unity/bundle_lighting.py)将 `LEVEL_COUNT` 替换为实际场景数。

[装配缓存](../../../../tools/importers/unity/unity_assembly_input.py)跟踪每个脚本的内容摘要。
修改运行库后重新编译工程，或使用编译器的固定包刷新流程。
独立运行时检查见[Lua 检查入口](../../../../tests/importers/unity/check_runtime.py)。
