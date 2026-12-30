# 渲染核心源码审阅

本次审阅固定在 `7a18d86a94d11ed1ae3c2c1304c4b29737a5c9aa`。
[星轨仪](../../../examples/render-only/create_demo.py)用五种材质和三盏灯绘制 54,312 个三角形。
从 Player 的首帧报告可以追到场景装配、光照、后处理和最终提交。

## 怎样读这一帧

用浏览器打开[渲染图查看器](../../../examples/render-graph/inspect.html)。
下载[首帧图报告](view.json)，通过“打开 JSON”载入。
选择 `character-main`，检查上游的深度与阴影，再搜索 `scene-color`。
[一帧的执行路径](../../architecture/frame-walkthrough.md)给出对应源码和断点位置。

| 想核对的行为 | 检查入口 | 本帧观察 |
| --- | --- | --- |
| 谁决定项目内容 | [纯渲染项目](../../../examples/render-only/RenderOnlyModule.cpp)和[项目装配](../../../src/app/ProjectRuntimeAssembly.cpp) | 空白模板的系统列表为空。星轨仪仅提供模型、相机和灯光等场景数据 |
| 谁声明资源依赖 | [场景帧图](../../../src/scenes/CharacterGraph.cpp)与[调度器](../../../src/render/graph/RenderGraphSchedule.cpp) | 主通道位于第 5 个执行位置，读 19 项，写 4 项 |
| 谁把材质送进着色器 | [材质帧](../../../src/render/scene_passes/SceneMaterialFrame.hpp)与[主绘制](../../../src/scenes/CharacterDraws.cpp) | 主绘制、深度、轮廓与阴影共用 128 字节布局 |
| 谁接收颜色 | [主帧录制](../../../src/app/AzureRenderFrame.cpp)与[显示管线](../../../src/render/features/screen_effects/DisplayPipelines.cpp) | `post-process-grade` 读取场景颜色、深度、法线和显示遮罩 |

图中有 10 个执行通道、25 项资源、24 条依赖记录和 31 条屏障记录。
通道名称沿用场景渲染器的名称。图中声明蒙皮或编辑器界面不代表发生了对应绘制。
资源区间表示首末访问位置。通道宽度和屏障条数无法换算成 GPU 毫秒数。

## 灯光对照

按[独立示例](../../../examples/render-only/README.md)的步骤绘制并保存首帧。
在 `assets/orbit.azurelevel` 中将 `fill` 的强度从 14 设为 0。
再次运行同一命令，将 `--capture-dir` 改为另一个空目录。
保留相机、几何、材质、画面尺寸、抗锯齿和时间步。

打开两个目录的 `frame_000000.png`。
观察球体右侧的高光和黄铜环的亮度。
以下 SHA-256 用于识别本机原始文件，跨设备复验以实际输出为准。

| 蓝色补光强度 | PNG 文件 SHA-256 |
| ---: | --- |
| 14 | `0071816da02b3cc5fc16e76ee2843a7129191ef133e68bf1deab9e6c4cfc1eb3` |
| 0 | `8dbeba855cd8a0a65ebed478d2f53222cf14ea5214e69cceb78ea05113fcee7a` |

设备为 NVIDIA GeForce RTX 4060 Laptop GPU，分辨率为 1280 × 720。
两次独立生成的首帧逐像素相同，图报告内容一致。
关闭补光后，921,600 个像素中有 113,879 个发生 RGB 变化。
其中 110,067 个像素的最大通道差超过 1，图报告保持一致。

Player 三次卸载后，分配器残留均为 0 个缓冲区和 0 张图像。
编辑器从同一工程启动并运行五帧，导出的视图包含 9 个执行通道。
查看器能载入两种报告，拒绝非法引用，保留最后一次有效选择。
独立离线页面在五种窗口宽度下复核了原图、检索、队列切换和键盘退出。

## 独立构建与来源

| 项目 | 核对结果 |
| --- | --- |
| 源码包 | `AzureRender-7a18d86a9.zip`，1,313 份内容文件与 1 份清单，共 16,946,225 字节 |
| SHA-256 | `6ecfa1eb6eea05d2495a8d57512df16d2cbc141a0baf7b89ba2b1f69a1e52093` |
| 二次导出 | 从同一提交分别导出两次，压缩包逐字节相同。带提交与脱离 Git 的两种校验均通过 |
| 环境 | Windows x64、MSVC 2022、Vulkan SDK 1.4.350.0、Ninja 和 vcpkg。空构建目录从本机缓存恢复 56 个包 |
| 依赖 | 两个宿主均使用 `AzureRenderOnly`。Player 的目标命令不包含探索、编辑器、几何进程、热重载与 AI 模块 |
| 自动测试 | Release 通过包内 20 项，另一个构建目录通过独立图示例 3 项。最小构建先单独编译热重载测试 |
| 迁移 | Player 验证公共资源、创建空项目，并从移动后的中文路径打开示例 |

按[源码导出](../../development/build-scopes.md#导出渲染源码)选择上述提交。
下载到本地的压缩包可用下面的命令核对。
构建、运行与更换灯光的完整步骤见解压目录的 [README](../../../examples/render-only/README.md)。

```powershell
$zip = "dist/source-review/AzureRender-7a18d86a9.zip"
Get-FileHash -Algorithm SHA256 $zip
python -B tools/package_source_review.py --revision 7a18d86a9 --verify $zip
```

完整配置有 896 项运行着色程序。
独立包排除来源条款待确认的黑洞示例及其 4 项程序。
其余 892 份 SPIR-V 共 316,511,492 字节。
解压版 Release 与完整工作区的 Debug、Release 逐项相同。

[第三方声明](../../../THIRD_PARTY_NOTICES.md)列出外部依赖的来源与使用范围。
物理与动画采样分别采用 Jolt 和 ozz。
作者代码的公开授权由项目所有者决定。
完整工作区的发布检查与图形回归单独记录。

## 代码结构复核

沿着[借鉴评估](../../research/2026-12-20-filament.md)和[分层计划](../../plans/2026-12-20-render-core.md)核对实施取舍。
本轮优先处理变体、资源所有权、项目规则、渲染图和灯光索引。
以下数字区分入口规模、重复实现与运行数据量。

| 入口 | 基线 `52f7fe961` | 审阅版 `7a18d86a9` | 移出的职责 |
| --- | ---: | ---: | --- |
| [场景生命周期](../../../src/scenes/CharacterSceneRenderer.cpp) | 5,293 行 | 359 行 | 资源准备、视图、光照、实例与录制 |
| [帧录制](../../../src/app/AzureRenderFrame.cpp) | 1,274 行 | 908 行 | 屏幕效果、调色常量和显示管线 |
| [图编译](../../../src/render/RenderGraph.cpp) | 742 行 | 429 行 | 调度、同步与快照 |
| [主材质](../../../shaders/mesh.frag) | 3,020 行 | 2,288 行 | 粗糙度、视图光照、级联与颜色合成 |

上表按两个 Git 快照的完整文件统计，包含同期协作改动。
仅合计 RC0 至 RC20 的 39 次提交，生产 C++ 净增 1,991 行，着色器净减 151 行。
生产 C++ 包括 `src`、探索和纯渲染模块中的 `.cpp`、`.hpp` 与 `.inc`。
新增诊断与模块分离也会增加代码，入口行数只反映职责分布。

[热重载目标](../../plans/2026-12-20-render-core.md#rc19-进程与开发工具分层)的独立构建从 144 个编译单元收窄至 5 个。
[分簇光照](../../plans/2026-12-20-render-core.md#rc6-分簇光照与材质响应)在 32 个点光与两盏投射灯的样本中复用相同索引区间。
索引数从 23,400 降至 2,600，逻辑数据量从 204,192 降至 120,992 字节。
这些结果分别说明依赖范围与输入规模。帧率仍需独立测量。

### 连续重复行

按文件去除行首尾空白，保留含字母或数字的源码行。
过滤常见整行注释、包含和编译指示，保留标识符、数值与内部空格。
同一行落入多个重复片段时只计一次。计数含原段、重复段以及接口声明。

| 范围 | 连续 6 行 | 连续 10 行 | 连续 15 行 |
| --- | ---: | ---: | ---: |
| 渲染相关 C++ 基线 | 1,022 | 526 | 274 |
| 渲染相关 C++ 审阅版 | 681 | 330 | 262 |
| 着色器基线 | 474 | 264 | 186 |
| 着色器审阅版 | 212 | 22 | 0 |

最长的两处重复来自空设备与 Vulkan 后端的同名接口声明。
保留显式覆盖便于编译器核对签名。
该方法无法识别改名后等价的实现，需结合调用关系复查。

在完整工作区的引擎目录运行下列 Python 代码可复算表格。
两个提交均须在本地 Git 中可读。

```python
from collections import Counter
from io import BytesIO
from pathlib import Path
import subprocess
import tarfile

def measure(rev, folders, width):
    data = subprocess.check_output(["git", "archive", rev, "--", *folders])
    blocks = []
    with tarfile.open(fileobj=BytesIO(data), mode="r:") as archive:
        for item in archive:
            if not item.isfile() or "third_party/" in item.name:
                continue
            if Path(item.name).suffix not in {".cpp", ".hpp", ".inc", ".vert", ".frag", ".comp", ".glsl", ".hlsl", ".slang"}:
                continue
            text = archive.extractfile(item).read().decode("utf-8-sig")
            rows = [s for s in map(str.strip, text.splitlines()) if any(c.isalnum() for c in s)
                    and not s.startswith(("//", "/*", "* ", "*/", "#include", "#pragma"))]
            blocks.extend((item.name, i, tuple(rows[i:i+width])) for i in range(len(rows)-width+1))
    counts = Counter(key for _, _, key in blocks)
    return len({(p, i+j) for p, i, key in blocks if counts[key] > 1 for j in range(width)})

for rev in ["52f7fe961", "7a18d86a9"]:
    for group in [["src/app", "src/render", "src/rhi", "src/scenes"], ["shaders"]]:
        print(rev, group, [measure(rev, group, n) for n in (6, 10, 15)])
```
