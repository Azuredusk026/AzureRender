# 叙事指令契约

`AzureNarrative` 持有指令和端口。
`AzureGameplayContracts` 提供共享的字段类型。
字段校验只依赖编译选项、标准库和 JSON。

两层的调用均为同步操作。
编辑插件与运行实例分别按项目构造只读注册表。
每次替换在文档线程或游戏线程上提交整份候选。
旧快照与最后一个读者一同释放。

指令来源是项目库集的 `narrativeCommands` 数据表。
表使用 `.azluadata` 包装，值的版本为 1。
标识符使用字母、数字、连字符、下划线和点。
每种指令声明一组输入和一组输出。
分支指定目标节点和目标输入端口。
普通台词的输入端口为 `in`。
台词、选项、指令出口和图上连线共用目标的输入端口定义。
目标指令有多个入口时，检查器允许按端口选择。
声明两端端口的回线从输出圆点引出，绕过卡片上方后接入目标圆点。
重叠的回线按边标识分道，水平范围分离时可复用同一行。
拖线和表单均按端口标识写回。
改接台词或跨关卡链接时清除旧端口。
处理器名是宿主能力的标识符。声明文件只包含数据。

参数和结果共用类型声明。
字符串可限定字节数或枚举集。
整数支持跨脚本可精确表示的区间。
数值必须有限，范围包含两个端点。
编辑器使用参数的默认值构造新节点。
静态检查与运行时要求实参完整匹配。

## 指令描述

每个项目可注册 256 种指令。
一个指令有 1 到 32 个输入、1 到 32 个输出。
参数和结果各可声明 128 个字段。
每个字符串最多 4096 字节，枚举最多 128 项。
标识符长度为 1 到 96 字节。端口在同一方向上唯一。

```json
{
  "version": 1,
  "commands": [{
    "id": "Ask",
    "title": "Ask",
    "category": "Flow",
    "color": "#9076ed",
    "execution": "await",
    "handler": "survey.open",
    "inputs": [{"id":"start"},{"id":"retry"}],
    "outputs": [{"id":"ok","label":"Confirm"},{"id":"back","label":"Cancel"}],
    "parameters": [
      {"id":"question","type":"string","minBytes":1,"maxBytes":80,"default":"Ready?"},
      {"id":"tries","type":"integer","minimum":1,"maximum":5,"default":1}
    ],
    "results": [{"id":"yes","type":"boolean"}]
  }]
}
```

`execution` 约定处理器的完成方式。

| 值 | 完成方式 |
| --- | --- |
| `invoke` | 调用指定处理器并取得出口 |
| `await` | 挂起当前流程，由玩法提交出口和完整结果 |
| `stage` | 向舞台适配器提交演出指令 |

`timeline` 默认为假。
时间键和舞台指令各有一个出口，结果字段为空。
挂起指令只在图中执行。
普通传值可选 `boolean`、`integer`、`number` 或 `string`。
`enum` 为字符串的可选值列表。
参数必填 `default`。结果字段由处理器提供。
目录拒绝未知字段、反向范围和越界默认值。

## 节点与时间键

控制节点只持有 `id` 和 `command`。
每条路由的键对应一个输出标识符。
`next` 和 `input` 指定目标节点和入口。
未指定输入的普通台词边连接目标的第一个入口。

```json
{
  "id":"ask",
  "command":{
    "type":"Ask",
    "params":{"question":"Ready?","tries":2},
    "routes":{
      "ok":{"next":"end","input":"in"},
      "back":{"next":"ask","input":"retry"}
    }
  }
}
```

台词节点可以携带按时间排序的 `cues` 数组。
键保存 `id`、`time`、`type` 和 `params`。
时间来自节点本地时钟，单位为秒。
单节点最多 512 键，键标识符在节点内唯一。
相同时间按文件顺序执行。编辑器保留其他轨道的相对顺序。

## 检查与扩展

`NarrativeCommandRegistry` 可读取项目表，也支持原生扩展逐项注册。
一份注册表只在构造期间写入。
编辑器与运行时均可调用 `inspectCommands` 收集节点诊断。
`validateCommands` 在加载边界拒绝有问题的图。
`AzureNarrative.Commands` 覆盖类型、端口、分支、重复项和时序。
