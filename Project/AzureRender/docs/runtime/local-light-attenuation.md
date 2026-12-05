# 局部灯光距离衰减

阶段索引为 NR3。
灯光形状契约提供距离衰减模型和指数。
场景文档、关卡、预设与场景交换共享该契约。
光栅及路径追踪通过同一着色函数消费显式模型。

## 配置

在关卡灯光的 `shape` 中选择距离衰减模型。

```json
{
  "type": "point",
  "falloff": "inverse-square",
  "falloffExponent": 2
}
```

`falloff` 默认为 `legacy`。
该值保持各渲染路径的默认衰减契约。
`falloffExponent` 默认为二，合法范围为 `(0, 64]`。
未知模型与非法数值在内容加载时拒绝。

距离和灯光半径均采用世界米制单位。
令 `s` 为距离平方，`r` 为灯光半径。
光栅与路径追踪使用下表中的距离权重。

| 模型 | 距离权重 |
| --- | --- |
| `smooth-inverse-square` | `max(1-(s/r²)²,0)² / (s+1)` |
| `inverse-square` | `max(1-(s/r²)²,0)² / max(s,2⁻¹⁴)` |
| `range-power` | `max(1-clamp(s/r²,0,1),0)^falloffExponent` |

平滑距离平方模型的分母偏移为一平方米。
范围指数模型使用范围内归一化距离。
点光和聚光可选用 `inverse-square`。该模型以一米处的逆平方项为强度基准，距离小于 1/128 米时将分母限制在 2⁻¹⁴ 平方米。
范围窗始终使用实际距离，权重在半径处及范围外为零。
例如半径为一米、距离为半米时，逆平方模型的权重为 3.515625，平滑模型的权重为 0.703125。
线光源使用 `smooth-inverse-square` 或 `range-power`，方向光的强度与距离无关。
聚光锥角权重随后与距离权重相乘。

距离窗参考 [Unity URP 2022.3 的局部光衰减](https://github.com/Unity-Technologies/Graphics/blob/2022.3/staging/Packages/com.unity.render-pipelines.universal/ShaderLibrary/RealtimeLights.hlsl#L53-L65)。
分母下限取自 [Unity 核心着色库的 HALF_MIN](https://github.com/Unity-Technologies/Graphics/blob/2022.3/staging/Packages/com.unity.render-pipelines.core/ShaderLibrary/Macros.hlsl)。

## 运行契约

形状配置随灯光进入场景渲染快照。
逐帧灯光缓冲区保留现有所有权和释放顺序。
光栅 GPU 灯记录为 144 字节，包含独立作用体积。
路径追踪的每灯记录为 128 字节。
模型和指数使用 `coneType.zw`。

路径追踪累计指纹包含模型与指数。
更改配置会使累计历史失效。
自发光三角形保留其面积光采样契约。
显式模型可用于室内照明与风格化范围灯。

## 验证

公开的表面响应测试包含 323 个 GPU 数值探针，其中 14 个覆盖三种显式模型的中心、近距离、半径边界及范围外采样。
关卡测试覆盖保存重开、默认值及非法配置。
路径追踪测试覆盖参数打包及历史失效。

`tools/native_render/light_lab.py` 提供十组实际画面。
夹具覆盖无光、点光、聚光、方向光及三种显式模型。
八位输出的衰减比值误差阈值为 3%。
精确算法由浮点数值探针独立验证。
路径追踪的三组参考画面覆盖平滑模型和范围指数模型，最大八位比值误差均低于 0.55%。

原生来源与接入范围见[衰减证据](../acceptance/nr/light-attenuation.md)。

## 室内夜景验证

[局部灯光实测](../acceptance/npr-room/evidence/2026-12-05/punctual-falloff-l2.json)记录公开夹具与室内场景的取样范围、程序摘要及八位颜色均值。
固定帧使用同一机位和姿态，每组仅切换指定灯的衰减模型。正式入口分别加载默认配置与四灯逆平方配置。
源帧人物姿态独立，脸颊、衣领和袖子按各自材质区域取样。

三盏点光切换后，桌面区域的红、绿、蓝通道均值分别增加 25.10、13.18、2.21 级。
单独切换聚光灯时，对应增量为 1.24、1.12、1.26 级。
四盏灯共同切换时，灯泡和书脊呈现暖色，上衣亮度也随之升高。
灯罩自发光取决于材质的发光输入。环境漫反射取决于场景探针与环境贴图。光栅阴影由主方向光提供。
