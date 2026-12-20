# 场景选项扩展

场景通过 [SceneSettingsRegistry](../../src/extensions/SceneSettings.hpp) 注册枚举选项。每个选项声明场景字段、命令行旗标、按序排列的合法取值、默认索引和引入该字段的渲染设置版本。需要运行时覆盖时，扩展还提供设置键和说明。宿主按注册次序写入场景文件，编辑器用字段名和数值索引计算文档指纹。

## 注册与所有权

1. 在场景模块定义枚举、默认值、数值映射及类型化读写接口。枚举值对应取值表中从零开始的索引。
2. 在[内置扩展装配](../../src/extensions/BuiltinSceneSettings.cpp)中调用模块的注册函数，并在[扩展构建清单](../../src/extensions/SceneSettingsTargets.cmake)中加入实现源文件。
3. 在命令行测试中核对帮助文本、缺值、非法值、重名冲突和第二种扩展的组合。场景测试覆盖保存重开、旧文件缺省值和版本迁移。带覆盖键的选项还需验证覆盖、重置和编辑指纹。

扩展装配单元首次调用时构造只读注册表，生存期覆盖进程。每份 `RenderSettings` 拥有独立的 `sceneSettings` 值快照，按字段名保存偏离默认值的选项。重置为默认值时移除对应记录。渲染器读取类型化配置，历史失效规则属于对应场景。

字段、旗标和非空覆盖键在注册表中各自唯一。旗标采用 `--` 前缀，场景字段和取值使用单个词元。注册表拒绝重复取值、越界默认值和保留字段 `sceneRenderer`。

命令行在遇到与宿主命令重名的扩展旗标时报告冲突。显式传给解析器的注册表只用于该次解析，独立工具可用同一注册表调用 `validate` 和 `migrate`。引擎的持久化与运行时路径使用内置扩展装配。

## 场景兼容性

场景选项位于角色显示设置和 `sceneRenderer` 之间，按注册顺序读取。缺失字段取模块默认值。

早于引入版本的配置在迁移时恢复该字段的默认值。未知值、重复字段和顺序错误会触发读取错误。增加选项时应保持既有字段顺序、枚举索引和取值拼写稳定。

[黑洞场景配置](../../src/scenes/BlackholeSettings.hpp)从渲染设置版本 5 起支持以下参数。

| 场景字段 | 命令行参数 | 合法取值 | 默认值 |
| --- | --- | --- | --- |
| `blackholeQuality` | `--blackhole-quality` | `performance`、`balanced`、`cinematic` | `cinematic` |
| `blackholeCamera` | `--blackhole-camera` | `front`、`orbit-left`、`high`、`close`、`over-shoulder` | `front` |

`render.blackholeQuality` 接受整数 0 至 2，分别对应表中三种画质。运行时覆盖只作用于画质。重置覆盖时恢复场景编写的值。相机或画质发生变化时，场景渲染器使累积历史失效。
