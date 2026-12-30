# 相机来源与渲染顺序

## 注册范围

一个 [CameraRegistry](../../src/runtime/camera/CameraRegistry.hpp) 对应一次输出组装。
`registerSource` 同步调用 `ICameraSource::collect`，收集 `CameraRenderRequest` 值。
`submit` 可直接登记单个请求，`clear` 开始新一轮收集。
来源抛出异常或出现重复编号时，保留注册前的请求集合。

`primary` 返回指向主相机请求的指针，须在注册表清空或销毁前读取。
`resolve` 校验活动请求的依赖和目标，返回独立的 `CameraStack`。
`ordered` 按执行顺序保存各请求。仅含离屏输出时，`base()` 返回空指针。

[游戏相机来源](../../src/runtime/camera/GameCameraService.cpp)使用节点编号标识相机。
它按插值后的场景求世界变换，从当前世界读取启用状态和优先级。
[参考视图](../runtime/scene-reference-camera.md)的校准锚点跟随相机移动。
场景、校准表和目标表在同步收集期间保持有效。

[视口来源](../../src/runtime/camera/ViewportCameraSource.cpp)提供编辑视图、诊断位姿与后备视图。
保留编号前缀 `@viewport/` 给宿主。
显式 QA 位姿携带临时覆盖标志，继承活动相机的裁剪平面。
投影存档和成像参数保持原有格式。

## 请求与输出组件

游戏相机使用 `azure.camera` 版本二。
另挂 `azure.camera-output` 版本一可指定输出。
缺省时为主相机候选，沿用视图渲染器并接收所有体积层。
逐字段编辑时先填 `target`，再将 `renderType` 切到 `target-texture`。
其他模式保留名称，只有离屏模式向宿主申请目标句柄。

| 请求字段 | 场景字段与含义 |
| --- | --- |
| `cameraId` | 节点编号或来源提供的稳定编号，在本次注册中唯一 |
| `renderType` | `base` 为主相机候选，`overlay` 为叠加相机，`target-texture` 为离屏相机 |
| `rendererId` | 视图渲染器的注册编号。空值继承宿主选择 |
| `priority` | 继承游戏相机的优先级 |
| `targetHandle` | 宿主从 `target` 名称解析的当前视图句柄。离屏句柄非零且只有一个写入者 |
| `volumeMask` | 32 位无符号掩码，位 N 选择[体积层](volume-components.md) N |
| `baseCamera` | 叠加相机指向的主相机。留空时跟随当前胜出者 |
| `dependsOn` | 项目来源可提供多个生产者。组件中的 `inputCamera` 添加一个前置相机 |

下例是反射相机的输出组件。宿主提供名为 `lake` 的目标。
掩码 2 选择编号为 1 的体积层。

```json
{
  "type": "azure.camera-output",
  "version": 1,
  "data": {
    "renderType": "target-texture",
    "target": "lake",
    "volumeMask": 2
  }
}
```

## 顺序与诊断

1. 离屏相机先按依赖排序，同时就绪时优先处理高优先级目标。
2. 编辑视图、诊断覆盖、游戏相机、后备视图依次拥有主视图选择权。
   同一来源类别先选优先级高的相机，同优先级选编号小的相机。
3. 叠加层在主视图之后绘制。独立层按优先级从低到高排列。
   指定主相机的叠加层仅随该主相机启用。

同阶段明确依赖优先于排序提示。同优先级按编号升序排列。
`resolve()` 检查缺失相机、错误父级、跨阶段逆向依赖和环路。
环路诊断列出回到起点的编号链。验证失败时调用方收到异常。

## 宿主使用

宿主链接 `AzureRuntime`，引用 `runtime/camera/GameCameraService.hpp`。
只使用视口和后备镜头时，引用 `runtime/camera/CameraRegistry.hpp`。
[镜头值](../../src/render/RenderCamera.hpp)只包含镜头描述和来源。
[镜头校验](../../src/render/CameraViewValidation.hpp)按位姿、投影、宽高比和参考标定检查输入。
注册、校验和排序可在准备渲染设置之前完成。

[投影函数](../../src/render/CameraProjection.hpp)负责矩阵、拾取射线和屏幕投影。
调用 `resolveCameraSettings` 时还需引入 [RenderSettings](../../src/render/RenderSettings.hpp)。
[模块检查](../../tools/cli/maintenance/check_module_boundaries.py)沿头文件依赖核对请求与配置的边界。

```cpp
#include "runtime/camera/GameCameraService.hpp"
#include "render/RenderSettings.hpp"

// 在组装本次视图的函数中收集请求。
CameraRegistry cameras;
GameCameraSource game(runtime, interpolatedScene, &referenceViews, &targets);
ViewportCameraSource viewport;
viewport.editor = editingView;
viewport.diagnostic = qaPose;
viewport.fallback = fallback;
cameras.registerSource(game);
cameras.registerSource(viewport);
const auto stack = cameras.resolve();
for (const auto& request : stack.ordered) {
    auto settings = resolveCameraSettings(request, defaults, runtime.world(), components, seconds);
    // 视图所有者以 request.camera 和本次设置准备场景帧。
}
```

各请求从同一份基础设置单独求值。
阴影覆盖随镜头裁剪，最远到当前远平面。
下限为近平面加上裁剪跨度的千分之一。浮点舍入时至少保留一个可表示间隔。

相机使用自己的位置与掩码混合体积，结果由[标准帧数据](render-view-resources.md)接收。
相机栈持有请求副本，目标资源的分配、录制和退休由视图所有者负责。
图内通道仍需显式声明附件读写。

单视图入口 `resolveGameCamera` 和 `selectRenderCamera` 共用注册表的主相机规则。
镜头选择可以早于离屏资源分配。缺失必需的参考视图时保留失败诊断。
现有窗口、反射与捕获入口继续管理各自的 GPU 提交。
单视图入口只选择镜头。按栈合成和逐相机掩码由消费完整请求的宿主启用。
[相机栈用例](../../tests/runtime/CameraStackTests.cpp)覆盖独立计划与单视图选择。

离屏和叠加各使用四个同类请求，按正反两种次序登记。
[排列枚举](../../tests/support/FourNodeOrders.hpp)按依赖筛选合法顺序，再按优先级和编号确定首选顺序。
用例核对最高位掩码、目标句柄、重复依赖和极端优先级。
有环时沿诊断链逐项复查实际依赖。
