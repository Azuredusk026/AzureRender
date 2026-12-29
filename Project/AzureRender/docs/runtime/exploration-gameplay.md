# 第三人称探索关卡

> 文档类型：使用指南与接口参考
> 适用于 Windows 编辑器与独立 Player

## 启动与操作

从 `assets_public/exploration/project.azureproject` 启动关卡。主角是 UE5 第三人称模板里的 Manny。走到右侧的蓝色向导身边，按 E 领取任务。收齐三件遗物后开启大门，进入室内目标区。

![Manny 与起点右侧的蓝色向导](../media/exploration.webp)

首次运行先[导入本机角色](../../projects/Core3CShowcase/README.md#本机资源)，再在引擎目录启动 Player。

```powershell
build/ninja-msvc-release/AzurePlayer.exe --project assets_public/exploration/project.azureproject
```

| 操作 | 行为 |
| --- | --- |
| WASD | 按相机方向移动 |
| 左右 Shift | 按住冲刺，松开回到步行速度 |
| 鼠标、滚轮 | 旋转相机、调整距离 |
| Space | 跳跃 |
| E | 触发当前提示目标 |
| R、Restart 按钮 | 重新加载当前探索关卡 |
| Esc | 释放鼠标，操作界面 |
| 点击游戏区域 | 恢复相机控制 |
| Pause / Resume 按钮 | 暂停或恢复固定模拟 |

路线经过开放区域、通道、检查点、坡道和室内。
界面显示目标、收集数量、路径提示与交互目标。
设计路线长一百三十八米，可连续重新开始。
环境制作见[探索路线与材质](exploration-environment.md)。

## 创建本机项目

完成导入后，创建工具从本机示例复制完整关卡，分配新的工程标识。主角和向导使用同一套骨架，主角有八个片段，向导只保留待机动作。

```powershell
python -B tools/create_playable_project.py --output "D:/Games/My Exploration"
```

本机资源的来源和导入步骤见[人形与场地](humanoid-assets.md)。`--character` 是独立的兼容性测试入口，接受带 `idle` 和 `walk` 的 glTF 或 GLB。

## 组件与实体

宿主在加载项目之前完成[探索模块装配](../../examples/exploration/README.md)。
交互目标由运行时提供。收集物、门、检查点和任务状态由项目安装。
组件使用反射存档，各类型声明自身版本。
Prefab 位于项目的 `assets/prefabs/`。
主角、引导角色、收集物、门与检查点具有独立模板。

| 类型 | 字段与规则 |
| --- | --- |
| `azure.interactable` | `range` 为 0.1 至 20 米，`offset` 为目标偏移。`prompt` 提示，`enabled` 控制可用性 |
| `azure.collectible` | `category` 标识类别，`collected` 表示已收集 |
| `azure.door` | `requiredCount` 为 1 至 99，`open` 表示已开启 |
| `azure.checkpoint` | `activated` 表示已触发，`position` 保存检查点位置 |
| `azure.task-state` | `started`、`collected`、`doorOpened`、`completed` 保存任务状态 |

选择模块检查有效节点、可用状态、距离和视线。等距目标按稳定节点身份排序。触发器参与任务事件，视线查询忽略触发器与玩家自身。

输入按下沿触发一次交互。收集物计数后在下一帧边界删除。门满足数量要求后移除碰撞并隐藏。目标区检查数量和开门状态，检查点记录触发状态。

## Lua 实体接口

`self` 句柄保存实体编号、节点身份和关卡版本。编号复用或切关后，句柄访问产生失效诊断。脚本初始化采用组件与结构副作用事务。

| 接口 | 行为 |
| --- | --- |
| `self:find(id)` | 返回受控实体句柄。缺失节点返回 nil |
| `self:has(type)` | 查询反射组件 |
| `self:interaction_target()` | 返回当前目标节点。无目标返回空字符串 |
| `self:get(type, field)`、`set(...)` | 读写反射字段，执行类型和范围校验 |
| `self:remove_component(type)` | 在帧边界移除可选组件 |
| `self:spawn(id, resource, position)` | 使用现有关卡资源，在帧边界创建节点 |
| `self:destroy()` | 在帧边界销毁当前节点 |
| `interact(actor)` | 接收玩家稳定节点身份 |

结构身份依赖 Transform 与 Renderable。生成要求有效资源、父节点和唯一身份。身份长度至多 128 字符，关卡节点容量至多 4096。当前关卡内，已使用的稳定身份保持预留。

成功初始化提交跨实体字段和结构操作。失败初始化保持有效对象与现行脚本状态。回调错误停止对应脚本，错误记录提供素材路径与原因。

运行时模型实例按在途帧维护关节、蒙皮与实例缓冲。容量增长发生在对应帧栅栏完成后。扩容更新当前帧描述符，其他在途帧保持自身缓冲。

## 验证入口

`PlayableQuest` 验证真实任务脚本、重复事件和重开事务。`Interaction` 与 `ScriptEntities` 覆盖选择和句柄失效。`RuntimeSpawnGpu` 验证真实 Vulkan 生成与退出释放。

```powershell
python tests/python/test_playable_player.py --executable build/ninja-msvc-release/AzurePlayer.exe --output build/quest-qa --capture
python tests/python/test_runtime_spawn_gpu.py --executable build/ninja-msvc-release/AzurePlayer.exe --output build/spawn-qa
```

路线报告保存逐帧任务、对象、交互、相机遮挡和关卡版本。工具使用生产输入，检查完成时间、两次重开、界面绘制和退出释放。Manny 的整关回放见[采集记录](../../portfolio/evidence/gameplay/manny.json)。

## 后续关卡

探索完成后按 E 进入平台跳跃关卡。
完成时按 R 可重新开始探索。
平台关卡也提供独立项目入口。
操作与机制见[平台关卡](platformer-gameplay.md)。
