# 脚本与玩法

> 文档类型：运行时说明
> 状态：生效
> 更新日期：2026-12-23
> 适用范围：Windows Player 项目运行
> 源码入口：`src/scripting/lua/ScriptRuntime.cpp`、`src/runtime/GameRuntime.*`
> 关联测试：`AzureEngine.ScriptRuntime`、`AzureEngine.ScriptPlayer`

## 职责与使用场景

ScriptRuntime 将 Lua 5.4.8 与 sol2 3.5.0 接入固定步运行时。脚本控制角色、访问反射属性、接收触发事件并请求关卡切换。它依赖 AssetDatabase、RuntimeLifecycle 和 GameRuntime。

## 数据与所有权

一个运行时持有一个 Lua 状态，每个脚本实体持有独立环境。基础函数和数学、字符串、表库进入环境，库表按实体复制。脚本通过 `self` 访问所属实体。

句柄包含实体、节点标识和场景版本，每次访问检查有效性。关卡替换或实体删除使句柄失效。延迟删除由 RuntimeLifecycle 持有，其执行独立于脚本对象的寿命。

宿主先销毁 ScriptRuntime，再销毁 GameRuntime，最后停止 RuntimeLifecycle。有效实体上的活动脚本在关闭时执行 `shutdown`。已失效实体释放环境，属性访问产生脚本错误。

## 生命周期与时序

固定步依次执行延迟操作、脚本更新、角色运动和物理。随后选择交互目标，发送交互与触发事件。Lua 的运动指令覆盖所属角色在该步的默认输入。暂停期间冻结模拟，单步推进一次。

脚本提供可选的 `init()`、`update(dt)` 与 `shutdown()`。事件回调为 `trigger(other, entered)` 和 `interact(actor)`。`dt` 单位为秒，当前为 1/60。事件参数使用稳定节点标识。

每 500 ms 检查入口、库清单、库源文件和数据表。
宿主在同一候选环境依序执行库和入口，再校验回调。
候选的 `init` 在暂存状态执行。
初始化成功后，当前脚本执行 `shutdown`，宿主提交候选属性和副作用。

候选失败保留当前代码、属性与关卡请求。跨实体属性和结构操作参与初始化事务。相同失败源文本仅尝试一次，再次修改后重试。关卡与渲染资产变化通过关卡事务提交。

## 接口契约

所有调用使用 Lua 的冒号语法。通过当前句柄或 `find(id)` 返回的句柄读写组件。组件必须存在，字段名称来自反射注册表。玩法修改在运行时回调中执行。

| 接口 | 输入与结果 |
| --- | --- |
| `self:alive()` | 返回句柄是否有效 |
| `self:find(id)` | 查询稳定节点，缺失时返回 nil |
| `self:has(type)` | 查询组件是否存在 |
| `self:interaction_target()` | 查询玩家当前交互目标节点 |
| `self:action(name)` | 返回动作的持续按下状态 |
| `self:pressed(name)` | 返回当前固定步的按下沿 |
| `self:move(x, z, jump)` | 设置水平运动与跳跃请求。数值须有限 |
| `self:get(type, field)` | 返回反射字段值 |
| `self:set(type, field, value)` | 按反射范围与类型事务校验字段 |
| `self:destroy()` | 下一固定步删除当前实体 |
| `self:spawn(id, resource, position)` | 下一固定步使用现有资源创建节点 |
| `self:remove_component(type)` | 下一固定步移除可选组件 |
| `self:load_level(reference)` | 将资源引用交给宿主的关卡请求处理器 |
| `self:preload_level(reference)` | 后台准备目标关卡，当前关卡继续运行 |
| `self:level_ready(reference)` | 查询目标关卡的资源与渲染准备状态 |
| `self:cancel_level_load()` | 取消待处理的预加载或切换请求 |
| `self:level_load_error()` | 读取关卡会话的最后一条加载错误，空字符串表示当前无错误 |
| `self:set_animation_parameter(name, kind, value)` | 按声明类型设置当前动画图的参数 |
| `self:set_animation_parameters(entries)` | 一次提交一组具名动画输入 |
| `self:play_animation_state(state, entries)` | 提交具名输入并从指定基础状态的起点立即播放 |
| `self:set_linked_animation_parameters(nodes, entries)` | 同步写入当前动画图与指定节点的动画图 |
| `self:trigger_animation(name)` | 置位当前动画图的一次性触发器 |
| `self:audio_play()` | 播放当前实体的音频源 |
| `self:try_audio_play()` | 在运行回调中尝试播放，成功返回 `true`，资源或设备失败返回 `false` |
| `self:audio_stop()` | 停止当前实体音源的播放 |
| `self:audio_pause(paused)` | 暂停或继续当前实体音源，保留播放位置 |
| `self:audio_playing()` | 查询当前实体音源是否正在播放 |
| `self:audio_position()` | 获取当前实体音源的播放位置，单位为秒 |
| `self:ui_text(id, text)` | 设置游戏界面的纯文本 |
| `self:local_datetime()` | 获取[会话日历](#会话日历)的本地时间，格式为 `yyyyMMddHHmmss` |
| `self:request_player_exit()` | 在当前更新成功后向本次游戏会话提交[退出请求](#退出请求) |

关卡请求处理器负责排队，主循环在固定步之外准备和提交关卡。修改接口在顶层代码中调用产生错误。数组需稠密，最多 1024 项，嵌套深度最多 16。

项目 Player 和编辑器播放会话使用同一关卡准备接口。Lua 和托管脚本均可先请求预加载，逐帧检查就绪或错误，再调用关卡切换。初始化回调中的切换、预加载和取消随初始化事务提交。

## 退出请求

项目在确认退出、写完必要的存档并完成结束画面后，在 `update` 内调用 `self:request_player_exit()`。托管脚本在 `Update` 中使用 `Self.RequestPlayerExit()`。调用后应结束当前更新，避免继续处理输入。

同一会话的多次请求合并为一次。宿主在回调成功返回后提交请求，更新失败或回调中断时丢弃本次请求。初始化、结束回调及回调之外调用会报错。

独立 Player 同步游戏界面时消费请求，通过前端正常结束主循环并释放资源。编辑器保留窗口，定长画面采集继续由采集帧数控制。

## 会话日历

[游戏会话](../../src/runtime/GameRuntime.hpp)按需挂载[日历服务](../architecture/runtime-services.md)。
默认从系统读取日期和时间。Lua 与托管脚本通过同一宿主读取。
固定步长、音频和物理继续按各自时间推进。

主线程可用 `pinLocalDateTime` 固定日期，以 `useSystemDateTime` 恢复系统时间。
固定值随会话保留，换关时继续有效，退出后释放。系统时钟和其他会话保持原样。
输入为 14 位十进制数字，采用公历和 24 小时制，年份范围为 0001 至 9999。
非法日期、小时、分钟或秒会被拒绝，当前值保持不变。

[验证端点](../../src/app/AzureRenderValidation.cpp)通过 `game.calendar` 查询时间及固定状态。
写入仅用于 Player 的离线验证脚本，需同时启用 `--headless` 和 `--fixed-frame-step`。
实时端点和编辑器只接受查询。涉及每日奖励、日历分组或跨日记录时使用独立测试存档。

```json
[
  {"op":"input","domain":"game-calendar","event":{"action":"pin","localDateTime":"20240229235959"}},
  {"op":"query","name":"game.calendar"},
  {"op":"input","domain":"game-calendar","event":{"action":"pin","localDateTime":"20240301000000"}},
  {"op":"input","domain":"game-calendar","event":{"action":"system"}}
]
```

[脚本契约](../../tests/ScriptBackendContractTests.cpp)核对跨世纪闰年、无效输入和会话隔离。
[独立 Player](../../tests/python/test_script_player.py)在跨月时按脚本读取的日期触发跳跃。
[实时连接](../../tests/python/test_live_game_state.py)核对改写请求被拒绝后的查询、移动和换关。

Windows 验收使用会话独立的测试档。Release 任务 11845 通过七项回归。
任务 11848 的 CoreCLR 使用本机默认 9.0.21，与项目指定的 9.0.22 不符。
验签并逐文件核对本机包后，任务 11854 只在子进程指定 9.0.22。
模块边界、三种脚本后端、项目启动、存档、生命周期和实时连接共九项通过。

Debug 任务 11852 在构建第 484 项达到调度时限。
任务 11857 续编独立 Player，界面、演出与脚本实体三项通过。
任务 11860 通过脚本运行时回归。
任务 11861 通过含跨月跳跃的五项 Debug 回归。

编辑器 Release 构建在任务 11862 和 11865 分别达到调度时限。
任务 11869 续编完成，链接 `AzureRender.exe`。

## 动画图输入

运行回调可向当前实体的[第六版或第七版动画图](animation-graph.md)写入参数。
参数名和类型须与图中声明一致。
`float` 接受有限单精度范围内的数值。
`int` 接受 32 位有符号整数，`bool` 接受布尔值。

```lua
function update(dt)
    self:set_animation_parameter("ready", "bool", true)
    self:set_animation_parameter("weight", "float", 0.25)
    self:set_animation_parameter("index", "int", 2)
    if self:pressed("confirm") then
        self:trigger_animation("start")
    end
end
```

触发器使用 `trigger` 声明，命中转换条件后消耗。
角色运动数据在图求值前写入，覆盖同名脚本参数。
参数声明不匹配或动画器不可用时，脚本收到运行错误。
初始化阶段的输入也会触发错误，动画图保持原状态。

### 剧情同步

`entries` 为一至 128 个名称和值组成的二元数组，名称唯一。
参数类型取自各图声明。触发器接受布尔值。
`nodes` 只列出额外的节点标识，可指定一至 127 个不同节点。
宿主先校验所有目标和参数。任一项失败时保留整组原值。

```lua
function on_line(actor, motion, face, amplitude, gaze)
    actor:set_animation_parameters({
        {"MotionType", motion}, {"Facial", face},
        {"MouthWeight", amplitude}, {"LookScale", gaze}
    })
end
```

上例的函数由项目在运行回调中调用。
共享动作的道具可通过 `actor:set_linked_animation_parameters({"prop"}, {{"MotionType", motion}})` 同步。
各图仍独立维护其余参数、事件和时钟。
托管脚本调用 `SetAnimationParameters` 或 `SetLinkedAnimationParameters`，传入同结构的 JSON 数组。

剧情切入和恢复可调用 `actor:play_animation_state("Reading", {{"MotionType", 2}, {"EnterStory", false}})`。
托管接口为 `PlayAnimationState(string state, JsonNode? entries)`。状态和输入须由目标动画图声明。
状态不存在或输入校验失败时，当前状态、事件和参数保持原值。

此操作从零重播基础状态，清除旧基础状态的待取事件、排队过渡和分支信号。
连续层保留时钟，显式要求随基础状态重启的片段层遵循图配置。
未在输入中覆盖的触发器仍可驱动下一次过渡，调用者应在同批输入中将过期触发器置为 `false`。
普通动作继续使用参数驱动的图过渡。

## 线程与同步

Lua 状态、回调、重载和关卡请求均在主线程执行。脚本使用运行时组件，渲染器消费场景快照。GPU 准备失败由关卡事务保留当前 World 与渲染器。

## 序列化与兼容

`azure.script` 组件使用版本 2，入口由 `asset` 指定。
`asset` 支持 UUID 和虚拟路径。
`enabled` 控制该节点的脚本运行。
版本 1 的组件以空库清单加载。

可选字段 `librarySet` 引用 `.azlualibs` 资产。
版本 1 的清单包含 `schemaVersion` 和有序的 `libraries` 数组。
数组可包含最多 16 个唯一的挂载内 `.lua` 引用。
清单、库和入口合计最多 1 MiB。

资产扫描记录关卡、清单与源文件的依赖。
发布包复制项目挂载及这些资源。
Player 和编辑器预览按清单顺序加载库。
托管脚本资产使用 `.azscript`。

## Lua 数据表

版本 2 的库清单可给脚本绑定独立的 JSON 数据。
项目用它保存多语言文本、商品价格和事件参数。
每个实体在运行库代码前获得一份独立的 `datasets` 表。
无清单和版本 1 的脚本沿用原有环境。

例如，项目创建 `assets:/shop.azlualibs`。
脚本组件的 `librarySet` 引用该清单。

```json
{
  "schemaVersion": 2,
  "libraries": [],
  "tables": [
    {"name": "catalog", "asset": "assets:/prices.azluadata"}
  ]
}
```

`tables` 有 1 至 16 项。名称和资源路径在清单内各自唯一。
名称由 1 至 64 个英文字母、数字或下划线组成，首字符限字母或下划线。
路径指向项目挂载中的 `.azluadata` 文件。
资产数据库记录从关卡到清单再到各表的依赖。

`prices.azluadata` 使用以下结构。

```json
{"schemaVersion": 1, "value": [{"id": "tea", "price": 8, "available": true}]}
```

入口通过 `datasets.catalog[1].price` 读取价格。
根值为对象或数组。对象保留字符串键，数组从 1 开始编号。
叶值支持布尔值、字符串、有符号 64 位整数和有限浮点数。
重复键和 `null` 会使加载失败。
整数写法超出有符号 64 位范围时拒绝加载。
带小数点或指数的数值按浮点数处理。

清单、库和入口仍共享 1 MiB 的代码预算。
同一实体的主表文件合计至多 4 MiB，含封装在内至多 262,144 个值。
每个容器和标量各算一个值，键名不计数。
从文件根的第 0 层算起，最深为第 32 层。

运行时按值导入，脚本对表的修改仅在本实体当前环境有效。
宿主在主线程上随脚本重载重新构建数据。
数据解析或候选初始化失败时保留正在运行的环境。
修正文件后由下次检查重试。持久状态通过项目存档保存。

### 分文件数据表

第二版 `.azlualibs` 的表声明可增加有序的 `modules` 数组。
每项是同一工程挂载体系内的 `.azluadata` 引用，和主表一起登记为资源依赖。
一个清单最多声明 256 个模块。

引用须唯一且使用正斜杠，路径中不接受点目录或父目录。
单模块沿用 4 MiB 与 262,144 个值的上限。
所有模块合计上限为 32 MiB 与 1,048,576 个值，单独计入当前实体的装载预算。

```json
{
  "schemaVersion": 2,
  "libraries": [],
  "tables": [{
    "name": "catalog",
    "asset": "assets:/catalog.azluadata",
    "modules": ["assets:/north.azluadata", "assets:/south.azluadata"]
  }]
}
```

主表的 `value` 为对象。
模块同样使用第一版封装，`value` 为非空对象，各字段为数组或字典。
数组按清单顺序追加，字典按键合并。

字段类型冲突、重复字典键、标量覆盖和重复挂载引用都会拒绝候选版本。
模块只包含数据。
脚本继续通过 `datasets.catalog` 读取装配结果。

首次载入和显式重载会读取实际字节。
运行中的定时探测复用物理路径、修改时间和长度均相同的模块。
使用保留原时间戳的外部工具修改等长内容后，可主动重载。

初始化在基础的 100,000 条 Lua 指令之外，每个已验证模块值增加 192 条指令，总增量上限 12,000,000 条。
逐帧更新和事件回调继续使用各自的固定预算。

### 运行实例的数据表预览

宿主可以在首次更新或重载前调用 `IScriptRuntime::setPreviewDataset`，传入一个 `ScriptDatasetSnapshot`。
接口接收项目挂载引用和数据表的完整 JSON 字节。分文件表同时提供 `modules`，逐项保存挂载引用和文件字节。模块数量、顺序与引用须和库清单一致。后端不具备此能力时返回 `false`。
Lua 后端校验已有文件、扩展名、数据版本、数值和容量。
同一实例只接受一次有效绑定。无效输入与运行期间的请求会报告错误。

库清单声明的表引用与快照完全相同时，本实例使用快照内容。
该表和其他表共用原有字节与值数量预算。
入口、库与其余数据表继续参与热重载。
暂停和恢复沿用同一快照，关闭实例后释放。新实例重新加载项目文件。
宿主与 Lua 脚本都不会把快照写回工程。

### 数据表验证

[脚本运行时测试](../../tests/ScriptRuntimeTests.cpp)用商店和预览两个实体读取同一目录。
检查项包括中文、数值边界、重名、依赖索引和候选初始化失败。
[独立 Player 回放](../../tests/python/test_script_player.py)使用双关卡的导航配置。
第一关修改导航选项后，第二关从原始数据读取起始值。
另一个脚本触发错误时，导航脚本继续运行。

## 脚本变量观察

[IScriptWatch](../../src/runtime/IScriptWatch.hpp) 是可选接口。宿主在脚本所属线程上调用。
需要观察时，在首次更新或重载前调用 `enableWatch()`。
Lua 后端为每个脚本环境建立独立的 `editor_watch` 表。独立 Player 默认关闭观察，脚本可以通过表是否存在判断。

下例使用项目已绑定的 `collect` 动作，并公开同一组背包变量。

```lua
local bag = { coins = 4, opened = false }
if editor_watch then editor_watch.inventory = bag end

function update()
    if self:pressed("collect") then bag.coins = bag.coins + 1 end
end
```

脚本可直接公开布尔值、有符号 64 位整数、有限浮点数和 UTF-8 字符串，也可将一组字段放入子表。
脚本替换状态表时应更新公开引用。
[Lua 读取器](../../src/scripting/lua/ScriptWatchReader.hpp)只读取表内已有的键值。
读取过程跳过函数、深层表和不支持的键，保留忽略数量。读取代理表时不会触发元方法。
关闭观察时，宿主获取的快照标记为 `enabled=false`。

| 单次读取范围 | 上限 |
| --- | --- |
| 活跃脚本实例 | 64 |
| 访问的键值对 | 512 |
| 输出字段 | 256 |
| 组名或字段名 | 64 字节，非空 |
| 字符串值 | 256 字节 |

名称和值采用单行 UTF-8 文本，排除 ASCII 控制字符。
达到上限且仍有待处理内容时，结果标记为 `truncated`。此时可以查看已有值，更新参考值的请求会被拒绝。
`captureWatch()` 返回独立副本，按节点、脚本资源、组和字段名排序。
`pinWatchReference()` 固定当前实例的非空快照，`clearWatchReference()` 清除参考值。
运行时关闭时释放快照。字段与参考值均不进入关卡、用户存档或编辑历史。

## 平台行为

Windows Player 在项目运行中启用脚本，W/A/S/D 和空格由动作系统提供。P 控制暂停，O 控制单步。Android 为 Deferred。

## 使用示例

将公开示例复制到可写目录并启动 Player。示例包含角色、地板与传送门，角色进入传送门后加载第二关卡。

```powershell
Copy-Item 'D:/AzureEngine/share/AzureRender/assets_public/gameplay' './MyGame' -Recurse
& 'D:/AzureEngine/bin/AzurePlayer.exe' --project './MyGame/project.azureproject'
```

角色脚本位于 `assets/player.lua`，传送门脚本位于 `assets/portal.lua`。角色速度由初始化回调写入反射字段。测试将 `autoplay` 设为 true，验证持续移动和关卡切换。

```lua
function update(dt)
    local x = self:action("move-right") and 1 or 0
    self:move(x, 0, self:pressed("jump"))
end
```

## 诊断与排错

语法和运行错误记录资产路径与 Lua 堆栈，运行错误禁用对应脚本。诊断最多保存 128 项。`--runtime-report` 输出 `activeScripts`、`scriptErrors` 和模拟累计耗时。

每次顶层执行和回调设有十万条 Lua 指令预算，超限产生隔离错误。源文件上限为 1 MiB。脚本面向本地可信项目，内存和 C 函数耗时由宿主环境约束。

## 验收与证据

ScriptRuntime 覆盖错误、死循环、反射、初始化事务、重载和句柄失效。ScriptPlayer 使用真实 Vulkan 验证角色移动、触发器、切关和错误隔离。Release 门禁使用移动后的安装树运行同一公开示例。

执行 `ctest --test-dir build/ninja-msvc-debug -R AzureEngine.Script --output-on-failure`。完整结果与性能记录见 [G4 验收](../acceptance/g4/2026-10-04.md)。

## 参考来源

[Lua 5.4.8](https://www.lua.org/versions.html) 和 [sol2 3.5.0](https://github.com/ThePhD/sol2/tree/v3.5.0) 使用 MIT 许可证。依赖由 vcpkg 固定基线与 Lua 版本覆盖安装，许可证进入发布清单。

适配使用 sol2 的 `state`、`environment`、`protected_function` 和 Lua 指令钩子。参考安装头 `sol/environment.hpp` 与 `sol/protected_function.hpp` 的公开接口。绑定代码由项目实现。

MSVC 对 sol2 表情符号字面量产生 C5321。包含 sol2 头时局部关闭此警告，项目代码继续使用严格警告。对应验证为 Debug、Release 构建和真实 Player 测试。


已装配呈现服务时，停止和暂停可用于尚未加载的音源。
这两种操作保持无活动音源状态。
加载失败诊断继续保留，显式播放可重试资源。
