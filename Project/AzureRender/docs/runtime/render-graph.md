# 渲染图运行时说明

> 文档类型：运行时说明
> 状态：生效
> 更新日期：2026-12-20
> 适用范围：公共帧与场景 Renderer 的资源使用声明和顺序编译
> 源码入口：`src/render/RenderGraph.hpp`、`src/render/RenderGraph.cpp`
> 关联测试：`tests/RenderGraphTests.cpp`

## 职责与使用场景

`RenderGraph` 保存帧内资源和 Pass 的读写声明，并生成满足依赖的执行顺序与 RHI 屏障。Character 注册蒙皮、阴影和主场景 Pass。Blackhole 注册阴影清理、光线追踪、Bloom、历史累积和场景合成 Pass。

宿主再加入后处理、HUD、编辑器界面、捕获和 Present Pass。Pass 回调仍负责调用 RHI 记录具体绘制、计算和复制命令。

## 数据与所有权

图对象按整数 ID 持有资源和 Pass 声明。
导入方提供图像或缓冲区的初始状态，保留资源所有权。
编译器先构造临时结果，完成调度、同步与瞬态资源筛选后一起交付。

同一对 Pass 可以通过多个资源和显式约束建立依赖。
调度器按目标 Pass 编号依次处理声明。
每个前驱只需检查出边表的末项，即可去掉重复目标。
诊断快照仍保留每条依赖的原因和资源。

## 生命周期与时序

每帧导入公共附件和场景缓冲区，注册 Pass 并声明读写关系。
宿主调用 `compile`，按需绑定瞬态资源，再调用 `execute`。
宿主的资源池在帧提交完成后复用捕获回读缓冲区。
Blackhole 渲染器管理跨帧的历史图像。

| 状态 | 可用操作 | 错误处理 |
| --- | --- | --- |
| 声明中 | 修改声明或编译 | 编译失败时保留声明和错误文本，执行顺序与屏障为空 |
| 已编译 | 取快照、绑定瞬态资源。无待绑定资源时可执行 | 修改声明使编译结果失效。申请失败时撤回本次已取得的租约 |
| 已绑定 | 在所属提交内读取和执行 | 拒绝改写、重编译和再次绑定，保留原有执行计划 |

命令、缓冲区屏障、已绑定图像屏障和导入图像的布局还原都需要录制器。
缺少录制器时，调用方会在首个回调前收到异常。
执行期间禁止修改、重编译和递归执行同一个图。
回调抛出异常时解除执行标记，调用方负责丢弃已录制的部分命令。

## 接口契约

`addResource` 与 `addPass` 返回稳定的图内 ID。`read` 与 `write` 校验 ID，非法 ID 抛出 `std::out_of_range`。`compile` 成功时返回 `true` 并清空错误字符串。失败时返回 `false` 并保留诊断文本。

## 线程与同步

图对象只在帧编译线程修改。编译完成后，录制线程按执行顺序应用 RHI 图像与缓冲区屏障，再运行对应 Pass 回调。图像屏障包含旧布局、新布局、阶段和访问掩码。缓冲区屏障包含阶段和访问掩码。

## 缓冲依赖提交

编译结果按过程保存连续的缓冲依赖描述。
同一资源的连续读取共享一次完整的生产者可见性范围。
首个读取前的屏障覆盖该段全部读取阶段和访问位。
后续写入等待该段全部先行读取。
每个写入之后独立建立下一段读取范围。
`execute` 在过程入口调用批量记录接口。
图像依赖和过程回调保持各自的顺序。
预录命令的执行同样先提交本过程的缓冲依赖。

图对象持有描述至录制完成。
资源句柄按所属提交的生命周期保持有效。
具体分组规则见[RHI 同步契约](rhi-synchronization.md)。
当前原生兼容及成本见[命令准备验证](../acceptance/nr/read-scope-barriers.md)。

## 序列化与兼容

渲染图不进入资产和场景序列化格式。资源名称用于诊断，不作为持久化标识。

## 平台行为

图编译器使用标准 C++，Windows 可用。Android 适配保持 Deferred。

## 使用示例

```cpp
RenderGraph graph;
const auto color = graph.addResource("scene-color");
const auto pass = graph.addPass("scene");
graph.write(pass, color);
std::string error;
if (!graph.compile(error)) throw std::runtime_error(error);
```

## 诊断与排错

编译失败时先记录错误字符串和所有 pass 的名称、读写资源。ID 越界表示调用方保存了错误的图内句柄。GPU 屏障错误仍按 `docs/runtime/rhi-synchronization.md` 排查。

## 验收与证据

`AzureRender.RenderGraph` 验证读写顺序、屏障、冲突声明和非法 ID。
测试还检查失败后的状态、资源绑定与回调重入。
[独立示例](../../examples/render-graph/README.md)从访问矩阵计算依赖和可达性。
开发者可以在无图形设备的环境中复核调度、裁剪和快照。

## 参考来源

Piccolo RenderScene 的 pass 与资源组织方式用于概念校对。本实现保留 Azure Engine 自有 ID、测试和错误接口。
