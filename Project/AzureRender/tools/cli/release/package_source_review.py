"""Build and check standalone AzureRender source archives from a single Git commit."""

import argparse
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import posixpath
import re
import stat
import subprocess
from tempfile import TemporaryDirectory
from urllib.parse import unquote, urlsplit
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


MANIFEST = "source-manifest.json"
MAX_BYTES = 64 * 1024 * 1024
ENTRY_POINTS = {
    "examples/render-only/ReviewRoot.cmake": "CMakeLists.txt",
    "examples/render-only/README.md": "README.md",
}
REQUIRED = set(ENTRY_POINTS) | set("""
vcpkg.json THIRD_PARTY_NOTICES.md docs/architecture/frame-walkthrough.md
cmake/AzureDependencies.cmake cmake/AzureEngine.cmake cmake/AzureCharacterPrograms.cmake
cmake/AzureMaterialVariants.cmake cmake/AzureSceneShaders.cmake cmake/AzureShaderModules.cmake
cmake/AzureShaderPrograms.cmake cmake/windows-application.manifest
cmake/AzurePluginCatalog.cmake cmake/AzurePluginCatalog.hpp.in
src/app/cmake/ApplicationTargets.cmake src/render/RenderGraph.cpp shaders/mesh.frag
examples/render-only/CMakeLists.txt examples/render-only/RenderOnlyModule.cpp
examples/render-only/create_demo.py tests/python/engine_paths.py tests/python/test_render_review_demo.py tools/package_source_review.py tools/cli/release/__init__.py tools/cli/release/package_source_review.py
tools/spirv_layout.py tests/python/test_scene_shader_layout.py tools/render_capture_layout.py
tools/cli/__init__.py tools/cli/assets/__init__.py
tools/compile_shader_module.py tools/cli/assets/compile_shader_module.py
tools/generate_shader_types.py tools/cli/assets/generate_shader_types.py
shaders/modules/shared-layout.json
examples/render-graph/main.cpp examples/render-graph/check_schedule.cpp examples/render-graph/README.md
examples/render-graph/CMakeLists.txt examples/render-graph/inspect.html
tests/cmake/RenderEssentials.cmake tests/RenderGraphBlackboardTests.cpp tests/RenderGraphTests.cpp
tests/render/UniversalFrameDataTests.cpp tests/BloomPyramidTests.cpp
docs/acceptance/render-core/view.json
tests/RenderGraphResourceTests.cpp tests/RenderGraphGroupTests.cpp tests/ClusteredLightGridTests.cpp tests/ClusteredLightReceiverTests.cpp
tests/ComputePassTests.cpp tests/NullRhiTests.cpp tests/NullRhiPassTests.cpp tests/ViewBatchingTests.cpp
tests/SceneMaterialFrameTests.cpp
tests/RenderOnlyProjectTests.cpp tests/ScreenEffectsTests.cpp tests/HudGeometryTests.cpp tests/support/Check.hpp
tests/VulkanDeviceOptionsTests.cpp tests/CommandLineTests.cpp tests/DisplayPipelinesTests.cpp
tests/HotReloadTests.cpp tests/ProcessRunnerTests.cpp
tools/MaterialValidator.cpp tools/metagen/main.cpp tools/procedural/main.cpp
tools/asset-exchange/main.cpp tools/animation/AzureOzzBake.cpp tools/cloth/PanelTool.cpp
tools/msvc_env.bat tools/generate_script_bindings.py tools/cli/release/generate_script_bindings.py tools/fix_msvc_deps_prefix.py
tools/cli/maintenance/__init__.py tools/cli/maintenance/fix_msvc_deps_prefix.py
managed/EngineBindings/AzureObject.g.cs managed/EngineBindings/BindingContract.g.cs
schemas/script_bindings.json
assets_public/test_model.gltf assets_public/showcase_looks.json assets_public/toon_ramp_atlas.ppm
assets_public/toon_ramp_profiles.json assets_public/brand/azure-mark.svg
assets_public/fonts/NotoSansCJKsc-Regular.otf assets_public/fonts/NotoSansCJK-LICENSE.txt
assets_public/fonts/LatoLatin-Regular.ttf assets_public/fonts/RmlUi-Sample-Fonts-LICENSE.txt
third_party/gknextengine/LICENSE.txt third_party/nanosvg/LICENSE.txt third_party/imgui/LICENSE.txt
third_party/ImGuizmo/LICENSE.txt third_party/ImViewGuizmo/LICENSE.txt shaders/third_party/fsr1/license.txt
""".split())
DIRECTORIES = {
    "src": {".cpp", ".hpp", ".inc", ".cmake"},
    "shaders": {".glsl", ".comp", ".vert", ".frag", ".slang", ".hlsl"},
    "shaders/third_party/fsr1": {".h"},
    "cmake/vcpkg-overlays": {".cmake", ".patch", ".json"},
    "third_party/imgui": {".cpp", ".h"},
    "third_party/ImGuizmo": {".cpp", ".h", ".json"},
    "third_party/ImViewGuizmo": {".h", ".json"},
    "third_party/nanosvg": {".h", ".json"},
    "docs/licenses": {".txt", ".json"},
}


def selected(name):
    if name in REQUIRED:
        return True
    path = PurePosixPath(name)
    if path.as_posix() != name or not re.fullmatch(r"[\w./+-]+", name) or path.is_absolute():
        return False
    if any(p.startswith(".") or p.endswith(".") or p in {"tests", "build", "assets_private", "obj"}
           or re.fullmatch(r"(?i:con|prn|aux|nul|com[1-9]|lpt[1-9])", p.split(".")[0])
           for p in path.parts):
        return False
    # The traced disk shader references an external implementation. Keep the
    # entire example out of this bundle until its source terms are documented.
    if name.startswith(("shaders/blackhole", "src/scenes/BlackholeSceneRenderer")):
        return False
    if name.startswith("src/") and path.name == "CMakeLists.txt":
        return True
    return any(name.startswith(directory + "/") and path.suffix in suffixes
               for directory, suffixes in DIRECTORIES.items())


# The release and the small renderer review share one Git reader and one
# deterministic archive writer. Never enumerate the working tree for inputs.
REVIEW = "render-only"
CLEAN = "clean-engine"
CLEAN_MANIFEST = "MANIFEST.json"
CLEAN_MAX_BYTES = 128 * 1024 * 1024
WORLD = "assets_public/studiolights/world/"
WORLDS = {
    "studio_small_08": "studio_small_08.exr",
    "kloofendal_overcast_puresky": "kloofendal_overcast_puresky.exr",
    "evening_007b": "EveningSkyHDRI007B_2K_HDR.exr",
    "evening_007b_ldr": "EveningSkyHDRI007B_2K_TONEMAPPED.jpg",
}
TEMPLATES = {"narrative", "visual-novel", "studio-starter"}
EDITOR_EXTENSIONS = {
    "vfx_editor": ("AzureVfxEditor", "VfxEditorTests"),
    "material_graph": ("AzureMaterialGraphEditor", "MaterialGraphTests"),
}
CLEAN_INPUTS = set("""
CMakeLists.txt CMakePresets.json cmake/AzureInstallation.cmake cmake/AzureNotices.cmake
src/plugins/PluginTargets.cmake src/app/cmake/HostViewTargets.cmake
src/extensions/RenderPipelineTargets.cmake src/render/features/strands/CMakeLists.txt
src/gameplay/contracts/GameplayContracts.cmake src/editor/EditorTargets.cmake
src/plugins/narrative/NarrativeTargets.cmake src/plugins/ui_editor/UiEditorTargets.cmake
src/plugins/unity_import/UnityImportTargets.cmake src/plugins/animator_graph/AnimatorGraphTargets.cmake
src/plugins/audio_mixer/AudioMixerTargets.cmake
tools/ai_bridge.py tools/build_game.py tools/game_delivery.py tools/game_public_assets.py
tools/build_managed_scripts.py tools/check_module_boundaries.py tools/check_doc_style.py
tools/cli/release/build_game.py tools/cli/release/game_public_assets.py
tools/cli/release/game_delivery.py tools/cli/release/install_python_runtime.py
tools/cli/release/build_managed_scripts.py tools/cli/assets/studio_lights.py
tools/build_face_sdf.py tools/cli/assets/build_face_sdf.py
tools/cli/assets/build_toon_ramp_atlas.py tools/cli/assets/build_diffuse_band_ramp.py
tools/cli/maintenance/check_module_boundaries.py tools/cli/maintenance/editor_compiler_dependencies.py
tools/cli/maintenance/check_doc_style.py tools/importers/unity/compile.py tools/importers/unity/wizard.py
examples/project-templates.json examples/exploration/CMakeLists.txt examples/exploration/ExplorationModule.cpp
examples/exploration/ExplorationComponents.hpp examples/exploration/ExplorationDefaults.hpp.in
examples/narrative/project.azureproject examples/visual-novel/project.azureproject
examples/visual-novel/config/engine-settings.json examples/visual-novel/assets/sunset.azlut
assets_public/gameplay/project.azureproject assets_public/gameplay/assets/portal.lua
assets_public/gameplay/assets/hero.gltf assets_public/gameplay/assets/portal.gltf
assets_public/gameplay/assets/courtyard.azurelevel assets_public/gameplay/assets/destination.azurelevel
assets_public/scene_inspector/assets/cube.gltf assets_public/level.schema.json assets_public/project.schema.json
assets_public/narrative/director.lua assets_public/visual-novel/director.lua
assets_public/face_sdf_v1.png assets_public/showcase_environment.exr
managed/EngineBindings/AzureEngineBindings.csproj managed/SampleScripts/AzureSamples.csproj
managed/SampleScripts/types.json
third_party/dotnet/LICENSE.txt third_party/dotnet/THIRD-PARTY-NOTICES.txt
third_party/dotnet/source.json third_party/nanosvg/SOURCE.json
third_party/ImGuizmo/source.json third_party/ImViewGuizmo/source.json
docs/architecture/editor-plugins.md docs/architecture/render-pipeline.md docs/architecture/camera-stack.md
tests/cmake/Rendering.cmake tests/python/test_pipeline_startup_gpu.py
tests/render/AssetStreamQueueTests.cpp tests/PipelineCacheStoreTests.cpp tests/VulkanPipelineCacheTests.cpp
tests/render/RenderReloadTests.cpp tests/render/LevelSourceReloadTests.cpp tests/render/RenderReloadGpuTests.cpp
tests/render/ReloadFixture.hpp assets_public/resource_validation/mechanical_panel.gltf
examples/render-graph/main.cpp examples/render-graph/check_schedule.cpp examples/render-graph/README.md
examples/render-graph/CMakeLists.txt examples/render-graph/inspect.html
tests/cmake/Narrative.cmake tests/cmake/Workspace.cmake tests/EditorPluginTests.cpp
tests/plugins/EditorPackageIntegrationTests.cpp
tests/cmake/RuntimeAndTools.cmake tests/ResourceFrameTraceTests.cpp
tests/ScriptBackendContractTests.cpp tests/ScriptInteropTests.cpp
tests/ManagedModuleTests.cpp tests/ManagedScriptRuntimeTests.cpp tests/python/test_managed_build.py
tests/scripting/ManagedBuildFixture.hpp tests/scripting/ManagedBuildTests.cpp tests/scripting/ManagedEditorBuildTests.cpp
tests/NodeGraphCanvasTests.cpp tests/PreviewImageTests.cpp tests/HostGraphResourcesTests.cpp
tests/RenderPipelineTests.cpp tests/EnvironmentComponentTests.cpp
tests/python/test_distribution_notices.py tests/python/test_headless_player.py
tests/render/RenderPassEventTests.cpp tests/render/SceneGradeGpuTests.cpp tests/render/ScreenFeatureTests.cpp
tests/ocean/FeatureTextureBatchTests.cpp tests/ocean/OceanDftReference.hpp tests/ocean/OceanSpectrumTests.cpp
tests/ocean/StaticSnapshotTests.cpp tests/ocean/StaticShadowGraphTests.cpp tests/ocean/OneShotSubmissionTests.cpp
tests/volumetric_clouds/CloudMediumTests.cpp tests/granular/SurfaceMeshTests.cpp
tests/granular/SurfaceFieldTests.cpp tests/granular/SurfaceResourceChecks.hpp
tests/arch_reflection_history/CMakeLists.txt tests/arch_reflection_history/RenderViewReflectionHistoryTests.cpp
tests/strands/StrandGroomTests.cpp tests/strands/StrandFrameTests.cpp tests/strands/StrandPhysicsTests.cpp
tests/ui_editor/UiEditorTests.cmake tests/ui_editor/UiEditorTests.cpp tests/ui_editor/LayoutTests.cpp
tests/audio_mixer/AudioMixerTests.cmake tests/audio_mixer/AudioMixerTests.cpp
tests/animator_graph/AnimatorGraphTests.cmake tests/animator_graph/AnimatorGraphTests.cpp
tests/importers/unity/UnityImportTests.cpp tests/importers/unity/WizardTests.cmake
tests/importers/unity/test_unity_wizard.py tests/importers/unity/check_runtime.py
tests/importers/unity/catalog_evidence.py
""".split())
CLEAN_INPUTS |= {name for name in REQUIRED if not name.endswith((".md", ".html"))
                 and not name.startswith(("docs/acceptance/", "examples/render-graph/"))
                 and name not in {"examples/render-only/ReviewRoot.cmake", "tools/package_source_review.py",
                                  "tools/cli/release/package_source_review.py", "tests/python/test_scene_shader_layout.py",
                                  "tools/render_capture_layout.py"}}
CLEAN_INPUTS |= {"THIRD_PARTY_NOTICES.md", "docs/architecture/frame-walkthrough.md", WORLD + "catalog.json"}
CLEAN_INPUTS |= {f"examples/visual-novel/assets/{stem}.png" for stem in
                 "blink curtain guide idle mask normal sky smile talk town".split()}
CLEAN_INPUTS |= {f"tests/importers/unity/fixture/Assets/{stem}.png" for stem in
                 ("Baked", "Enamel", "Grade", "Sky")}
for _id, _image in WORLDS.items():
    CLEAN_INPUTS.update((WORLD + _image, WORLD + "previews/" + _id + ".exr", WORLD + "previews/" + _id + ".png"))

CONTENT_TYPES = {".azurelevel", ".azure2d", ".azluadata", ".azlualibs", ".lua", ".json", ".rml", ".rcss"}
STARTER = "examples/studio-starter/"
OPTIONAL_INPUTS = {STARTER + name for name in (
    "project.azureproject", "config/engine-settings.json", "GAME-GUIDE.md")}
OPTIONAL_INPUTS |= {STARTER + f"assets/{stem}.gltf" for stem in ("harbor", "lamp", "meteors", "pip")}
OPTIONAL_INPUTS.add("src/plugins/material_graph/prepare_reload.py")
for _folder, (_, _tests) in EDITOR_EXTENSIONS.items():
    OPTIONAL_INPUTS.update(f"tests/{_folder}/{_tests}{ext}" for ext in (".cmake", ".cpp"))
CLEAN_DIRS = {
    **DIRECTORIES,
    "src": DIRECTORIES["src"] | {".cs", ".csproj", ".h", ".inl"},
    "schemas": {".json"},
    "managed/EngineBindings": {".cs", ".csproj"},
    "managed/Narrative": {".cs"},
    "managed/SampleScripts": {".cs", ".csproj"},
    "tools/ai": {".py"},
    "tools/importers/unity": {".py"},
    "assets_public/importers/unity/runtime": {".lua"},
    "assets_public/narrative": {".lua"},
    "assets_public/visual-novel": {".lua", ".json"},
    "assets_public/playable_rules": {".lua", ".rml"},
    "assets_public/procedural": {".json"},
    "assets_public/gameplay/assets": CONTENT_TYPES,
    "examples/narrative/assets": CONTENT_TYPES,
    "examples/narrative/managed": {".cs"},
    "examples/visual-novel/assets": CONTENT_TYPES,
    "examples/studio-starter/assets": CONTENT_TYPES | {".azureanim", ".azuremix"},
    "tests/narrative": {".cpp", ".hpp"},
    "tests/support": {".hpp"},
    "tests/ui_editor/fixtures": CONTENT_TYPES | {".azureproject"},
    "tests/importers/unity/fixture/Assets": {".meta", ".asset", ".unity", ".mask", ".anim",
                                           ".controller", ".mat", ".prefab"},
}
GENERATED = {"BUILD-CLEAN.md", "README.md", "docs/tutorials/editor-interface.md",
             "docs/tutorials/editor-first-game.md", "examples/exploration/LegacyRuntime.json"}
CLEAN_SOURCE_ONLY = {"assets_public/exploration/project.azureproject"}
UNSAFE_PARTS = {"build", "dist", "archive", "experiments", "assets_private", "__pycache__", "cache",
                "obj", "bin", "node_modules", "private", "temp", "tmp", "captures", "logs"}
BINARY_TYPES = {".otf", ".ttf", ".png", ".jpg", ".ppm", ".exr", ".hdr", ".azlut"}
# New art, including embedded glTF buffers, requires a fresh review even if
# someone updates both the asset and its self-reported hash in a catalog.
MEDIA_DIGESTS = {
    "base": "6e49e22a57921388d6d56c3abe5e36da68aeed79ea1d9a4dc0b9e57a87c7307a",
    "studio-starter": "9987137e50823d67b953a9221c3298b3d1e457bb2ae76945f710b34faf121f4c",
}
PRIVATE_TEXT = re.compile(
    r"(?<![\w])(?:[a-z]:[/\\](?!Program Files[/\\]dotnet\b)|file:/{2,}|[/\\](?:home|Users|mnt|Volumes)[/\\])"
    r"|(?:~|%USERPROFILE%|\$\{?HOME\}?)[/\\]|\\\\[a-z0-9._-]+\\(?:Users|Share|Projects|[a-z]\$)\\"
    r"|(?:assets_private(?=[/\\])|\.azure[/\\]manny|experiments[/\\]thesis|archive[/\\](?:npr_room|endfield_native)|"
    r"examples[/\\](?:npr-room|endfield-atrium)|projects[/\\](?:npr-study|dune-sea|ember-grove))(?=[/\\]|$|['\"\s])"
    r"|-----BEGIN [A-Z ]*PRIVATE KEY-----|version https://git-lfs.github.com/spec/v1", re.I)


def portable_name(name):
    path = PurePosixPath(name)
    return (bool(path.parts) and path.as_posix() == name and not path.is_absolute()
            and re.fullmatch(r"[\w./+-]+", name)
            and not any(p.startswith(".") or p.endswith(".") or p.casefold() in UNSAFE_PARTS
                        or re.fullmatch(r"(?i:con|prn|aux|nul|com[1-9]|lpt[1-9])", p.split(".")[0])
                        for p in path.parts))


def clean_selected(name):
    if not portable_name(name) or name.startswith(("shaders/blackhole", "src/scenes/BlackholeSceneRenderer")):
        return False
    if name in CLEAN_INPUTS or name in OPTIONAL_INPUTS:
        return True
    path = PurePosixPath(name)
    if name.startswith("src/") and path.name == "CMakeLists.txt":
        return True
    if name.startswith("tests/importers/unity/") and path.name.startswith("check_") and path.suffix == ".lua":
        return len(path.parts) == 4
    return any(name.startswith(root + "/") and path.suffix in types for root, types in CLEAN_DIRS.items())


BUILD_GUIDE = r"""# AzureRender 从零构建

本包面向 Windows x64。请解压到短路径，在源码根目录打开 PowerShell。
使用空构建目录即可。首次安装依赖需要联网。

## 准备工具

安装 Git、Visual Studio 2022 C++ 桌面工具集、Windows SDK、CMake 3.31 和 Ninja。
安装 Vulkan SDK 1.4，确认 `VULKAN_SDK` 指向安装目录。
SDK 需带 `glslc`、`spirv-val` 和 `dxc`。窗口运行还需 Vulkan 驱动。
安装 Python 3.11 x64 和独立的 vcpkg。CMake 按 `vcpkg.json` 还原依赖。

```powershell
# 仅在尚未准备 vcpkg 时执行以下三行
git clone https://github.com/microsoft/vcpkg.git ..\vcpkg
git -C ..\vcpkg checkout d186940b2f0c4e8e5b4ff804af57d2a26fbfa091
..\vcpkg\bootstrap-vcpkg.bat -disableMetrics
# 已有完整 vcpkg 时，将此处改为它的目录
$env:VCPKG_ROOT = (Resolve-Path ..\vcpkg).Path
python -m pip install PyYAML numpy Pillow
```

## 配置、编译和检查

```powershell
$b = "..\azure-release"
$env:PYTHONDONTWRITEBYTECODE = "1"
.\tools\msvc_env.bat cmake --preset msvc-release -B $b -DBUILD_TESTING=ON -DVCPKG_MANIFEST_INSTALL=ON
.\tools\msvc_env.bat python -B tools/fix_msvc_deps_prefix.py $b
.\tools\msvc_env.bat cmake --build $b --parallel 4
$ninja = (Select-String '^CMAKE_MAKE_PROGRAM:[^=]+=' "$b\CMakeCache.txt").Line.Split('=',2)[1]
python -B tools/check_module_boundaries.py --source . --build-dir $b --ninja $ninja
$ctest = (Select-String '^CMAKE_CTEST_COMMAND:[^=]+=' "$b\CMakeCache.txt").Line.Split('=',2)[1]
& $ctest --test-dir $b -C Release --no-tests=error --output-on-failure -R 'NullRhi|AzureEditor[.]|AzureNarrative[.]'
```

每条命令应返回 0。边界报告的 `violations` 应为空。
`editorIsolation` 下的 `pluginIncludes` 和 `pluginLinks` 都应为 0。
默认构建包括编辑器、Player、空插件宿主、着色器和核心测试。
有 Vulkan 设备时可去掉最后一行的 `-R` 和表达式，运行全部测试。

## 安装与启动

```powershell
.\tools\msvc_env.bat cmake --install $b --config Release --prefix ..\AzureStudio
..\AzureStudio\bin\AzureRender.exe
```

在项目中心新建工程，或复制模板后打开工程文件。

```powershell
Copy-Item -Recurse .\examples\narrative ..\MyStory
..\AzureStudio\bin\AzureRender.exe --editor-project ..\MyStory\project.azureproject
```

[插件说明](docs/architecture/editor-plugins.md)列出项目装配规则。
[操作指引](docs/tutorials/editor-interface.md)列出常用入口。
可玩模板、车站短篇与夜航信标省去声音和视频，工作室环境保留四个 CC0 条目。
可直接复制 `examples/studio-starter`，从副本打开 `project.azureproject`。
按空格接听，选择近岸航线，依次按 A、A、D 输入三次脉冲，按回车发送。
声音轨道不随源码分发。混音面板可打开项目中的 `assets:/Mix.azuremix` 查看总线。
在工程清单中启用 `material-graph` 可编辑节点图、体积与相机栈。
常规运行使用烘焙的参考贴图。动态预览需要工程专用的着色器配置。
在上面的构建目录下完成编译后，关闭编辑器，对工程副本执行以下命令。

```powershell
$project = (Resolve-Path ..\MyStory\project.azureproject).Path
$profile = python -B src/plugins/material_graph/prepare_reload.py --project $project --catalog "$b\shader-reload.json"
if ($LASTEXITCODE -eq 0) {
    & "$b\AzureRender.exe" --editor-project $project --shader-reload $profile
}
```

Unity 导入使用配置时发现的 Python。移动安装目录后，可将
`AZURERENDER_UNITY_PYTHON` 指向已安装 PyYAML、NumPy 和 Pillow 的 Python 绝对路径。
托管脚本和 Slang 模块原型默认关闭。
按需在配置命令中追加 `-DAZURE_ENABLE_MANAGED_SCRIPT_PROTOTYPE=ON` 或 `-DAZURE_ENABLE_SHADER_MODULE_PROTOTYPE=ON`。
前者需 .NET 9 SDK 和 NativeAOT 工具，后者需 Slang 2026.8。
启用托管选项并保留测试时，默认构建还会生成 `AzureManagedDevelopmentCompiler`。
CoreCLR 增量构建测试使用临时工程。开发编译器与 Roslyn 库仅供开发使用。

`MANIFEST.json` 记录来源提交、各目录统计和逐文件 SHA-256。
统计只计载荷文件，清单自身除外。取得原包后，可在开始开发前复核文件。

```powershell
$m = Get-Content -Raw -Encoding UTF8 MANIFEST.json | ConvertFrom-Json
if ((Get-ChildItem -File -Force -Recurse).Count -ne ($m.fileCount + 1)) { throw '文件数不符' }
foreach ($f in $m.files.PSObject.Properties) {
    if ((Get-FileHash -LiteralPath $f.Name -Algorithm SHA256).Hash -ne $f.Value.sha256) { throw $f.Name }
}
```
"""
HELP = """# 编辑器操作

从项目中心打开工程。在「窗口」菜单中选择面板。
场景层级显示对象，检查器修改选中项，内容浏览器管理项目资源。
用 Ctrl+K 查找命令，Ctrl+S 保存场景。
Ctrl+Shift+S 保存所有已打开标签中的场景、界面文档、动画图和混音预设。

在工具菜单打开包管理器，按工程启用编辑工具。
工程清单中的 `plugins` 保存选择。
`narrative` 打开叙事写作，`ui-editor` 提供层级、组件库和检查器。
`unity-import` 启动 Unity 导入向导，`animator-graph` 编辑动画状态机。
`audio-mixer` 管理总线与试听。
`vfx-editor` 编辑发射器、粒子池与寿命曲线。
同时启用叙事和粒子编辑器时，在粒子面板顶部切换预览模式，切回后继续使用独立粒子时钟。
`material-graph` 提供材质节点图和相机栈预览，可在场景视口拖动选中物体的局部体积边界。

`npr-study` 提供镜头、材质阶段和计时面板。镜头数据由工程提供。
每个插件只登记一次。包管理器保留配置，在下一帧切换面板和命令。
在游戏视口试玩时使用项目输入。按 Esc 可取消当前面板操作，文本编辑时先结束输入。

参阅[新建与发布](editor-first-game.md)。
"""
FIRST_GAME = """# 新建与发布

1. 在项目中心选择空场景、可玩模板或叙事模板，填写名称并选择空目录。
2. 在场景层级选择对象，在检查器修改变换，保存场景。
3. 启动试玩，检查视口和输入。停止后继续编辑。
4. 使用已安装的编辑器打开发布面板，选择新的输出目录。
5. 发布后在新进程中试玩，核对场景和资源。

[编辑器操作](editor-interface.md)说明窗口和保存入口。
"""


def clean_docs(files):
    files["BUILD-CLEAN.md"] = BUILD_GUIDE.encode()
    files["README.md"] = """# AzureRender

从[构建指南](BUILD-CLEAN.md)开始，按需阅读[一帧的执行路径](docs/architecture/frame-walkthrough.md)、
[渲染管线](docs/architecture/render-pipeline.md)、[相机栈](docs/architecture/camera-stack.md)和[编辑器插件](docs/architecture/editor-plugins.md)。
发行依赖与许可见[第三方说明](THIRD_PARTY_NOTICES.md)。
""".encode()
    files["docs/tutorials/editor-interface.md"] = HELP.encode()
    files["docs/tutorials/editor-first-game.md"] = FIRST_GAME.encode()
    notice = "THIRD_PARTY_NOTICES.md"
    text = files[notice].decode().split("## 终末地离线资源读取")[0]
    text = text[:text.index("离线动画采样工具")] + text[text.index("| 依赖 |"):]
    text = re.sub(r"^(?:发布包使用 |`assets_public/third_person/|验收依据见|完整采用范围见|采用范围见|使用范围见).*\n",
                  "", text, flags=re.M)
    files[notice] = text.replace("公开 WAV 为项目生成的衰减正弦音效。", "").rstrip().encode() + b"\n"

    # Keep working source links; reduce links to workspace-only material to labels.
    for name in files:
        if not name.endswith(".md"):
            continue

        def local_link(match):
            label, target = match.groups()
            url = urlsplit(target)
            local = posixpath.normpath(posixpath.join(posixpath.dirname(name), unquote(url.path)))
            # The notices also ship with installed applications without source files.
            installed = name != notice or local == WORLD + "catalog.json"
            if url.scheme or target.startswith("#") or (local in files and installed):
                return match[0]
            return label

        files[name] = re.sub(r"\[([^\]]+)\]\(([^)\n]+)\)", local_link, files[name].decode()).encode()


def encoded_json(value):
    return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode()


def section(text, start, end):
    # Fail on layout changes instead of silently dropping a test or install rule.
    if text.count(start) != 1 or text.count(end) != 1 or text.index(end) <= text.index(start):
        raise ValueError(f"Review clean-engine CMake section: {start} .. {end}")
    return text[text.index(start):text.index(end)]


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise ValueError("Expected exactly one release input: " + before[:100])
    return text.replace(before, after)


def clean_build(files):
    def edit(name, before, after):
        files[name] = replace_once(files[name].decode(), before, after).encode()

    edit("CMakeLists.txt", "include(cmake/AzureContracts.cmake)", "set(AZURE_OMIT_BLACKHOLE_EXAMPLE ON)")
    edit("CMakeLists.txt", "Portfolio-first Vulkan stylized renderer", "AzureRender Studio")
    # Developer sessions, including CTest's Player, must not dirty the source.
    development = 'AZURERENDER_DEVELOPMENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"'
    edit("cmake/AzureEngine.cmake", development,
         development + ' AZURERENDER_DEVELOPMENT_CACHE="${CMAKE_CURRENT_BINARY_DIR}/cache"')
    edit("src/resources/ResourceLocator.cpp", 'return development / "build" / "cache";',
         'return std::filesystem::u8path(AZURERENDER_DEVELOPMENT_CACHE);')

    # Keep the serialized scene ID contract. Exercise an available override,
    # and verify the omitted renderer is rejected by both creation paths.
    pipeline = "tests/RenderPipelineTests.cpp"
    edit(pipeline, '    require(BuiltinRendererCatalog::createDocumentPipeline(loaded, "sample")->name() == "blackhole",',
         '''    rejected([&]{ static_cast<void>(BuiltinRendererCatalog::createDocumentPipeline(loaded, "sample")); },
             "Unknown extension ID: blackhole");
    auto available = loaded;
    available.pipeline = RenderPipelineSelection{"pathtracing", {}};
    require(BuiltinRendererCatalog::createDocumentPipeline(available, "sample")->name() == "pathtracing",''')
    edit(pipeline, '        require(registry.create(id)->name() == id, "Builtin pipeline ID changed");',
         '''        if (std::string_view(id) == "blackhole") {
            rejected([&]{ static_cast<void>(registry.create(id)); }, "Unknown extension ID: blackhole");
        } else {
            require(registry.create(id)->name() == id, "Builtin pipeline ID changed");
        }''')

    plugins = "src/plugins/PluginTargets.cmake"
    policy = files[plugins].decode()
    defaults = re.search(r'set\(AZURE_EDITOR_PLUGINS "([^"]+)"', policy)
    if not defaults:
        raise ValueError("Missing editor plugin defaults")
    targets = defaults[1].split(";")
    for folder, (target, tests) in EDITOR_EXTENSIONS.items():
        if f"include(src/plugins/{folder}/" in policy:
            if folder == "material_graph" and "src/plugins/material_graph/prepare_reload.py" not in files:
                raise ValueError("Missing shader preview tool for Material Graph")
            for ext in (".cmake", ".cpp"):
                if f"tests/{folder}/{tests}{ext}" not in files:
                    raise ValueError(f"Missing test input for {target}")
    # The source review build uses exactly the application's provider list.
    # Never amend the default or silently drop a plugin from the clean build.
    if len(set(targets)) != len(targets):
        raise ValueError("Duplicate default editor package")
    for target in targets:
        if not any(f"add_library({target} " in data.decode() for path, data in files.items()
                   if path.endswith(".cmake") and path.startswith("src/plugins/")):
            raise ValueError(f"Missing default editor provider in clean source: {target}")

    # Preserve the legacy runtime policy without mounting a historical sample.
    legacy = json.loads(files.pop("assets_public/exploration/project.azureproject"))["runtime"]
    files["examples/exploration/LegacyRuntime.json"] = encoded_json({"runtime": legacy})
    edit("examples/exploration/CMakeLists.txt", "../../assets_public/exploration/project.azureproject",
         "LegacyRuntime.json")

    name = "tests/cmake/Workspace.cmake"
    registration = files[name].decode()
    files[name] = (section(registration, "add_subdirectory(examples/render-only)", "add_test(NAME AzureEngine.SourceReview")
                   + section(registration, "add_executable(AzureEditorPluginTests", "# Editor productization contracts.")
                   + """include(tests/cmake/Narrative.cmake)
include(tests/cmake/Rendering.cmake)
include(tests/cmake/RuntimeAndTools.cmake)
# The default build must supply every registered test and the bare host.
get_property(targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS targets)
    if(target MATCHES "^Azure.*Tests$" OR target STREQUAL "AzureEditorBare")
        set_property(TARGET ${target} PROPERTY EXCLUDE_FROM_ALL FALSE)
    endif()
endforeach()
""").encode()
    name = "tests/cmake/Rendering.cmake"
    files[name] = section(files[name].decode(), "add_executable(AzureAssetStreamQueueTests",
                          "add_executable(AzureObjectShadowFilteringGpuTests").encode()
    name = "tests/cmake/RuntimeAndTools.cmake"
    # Keep script contracts, optional Roslyn and backend tests. The following
    # workspace workflows depend on fixtures outside the clean distribution.
    files[name] = (section(files[name].decode(), "add_executable(AzureResourceFrameTraceTests",
                           "    foreach(AZURE_BACKEND coreclr nativeaot)\n        add_test(NAME AzureEngine.ManagedWorkflows.")
                   + "endif()\n").encode()
    for name, start, end in (
        ("src/extensions/RenderPipelineTargets.cmake", "    add_executable(AzureBuoyMaterialTests",
         "    add_executable(AzureStaticSnapshotTests"),
        ("src/render/features/strands/CMakeLists.txt", "    set(model_dir", "    add_executable(AzureStrandFrameTests"),
        ("src/render/features/strands/CMakeLists.txt", "    add_test(NAME AzureRender.StrandProject", "endif()"),
    ):
        edit(name, section(files[name].decode(), start, end), "")

    # Keep the actual installer (binaries, shaders, templates, notices,
    # publishing tools and managed runtime). Supply the standalone help set.
    name = "cmake/AzureInstallation.cmake"
    for start, end, replacement in (
        ('install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/contracts/', 'if(MSVC)', ""),
        ("set(AZURE_DOCUMENTATION_FILES", "include(cmake/AzureNotices.cmake)",
         'install(FILES THIRD_PARTY_NOTICES.md DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender")\n'
         'install(DIRECTORY docs/tutorials DESTINATION "${CMAKE_INSTALL_DATADIR}/AzureRender/docs")\n'),
        ('install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/editor-game-ui.md"',
         'install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/schemas/script_bindings.json"', ""),
        ('install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/docs/runtime/physics-authoring.md"',
         'if(WIN32)\n    install(TARGETS AzureGameLauncher', ""),
    ):
        edit(name, section(files[name].decode(), start, end), replacement)


def clean_templates(files):
    name = "examples/project-templates.json"
    catalog = json.loads(files[name])
    catalog["templates"] = [t for t in catalog["templates"] if t["id"] in TEMPLATES]
    for item in catalog["templates"]:
        if item["id"] == "studio-starter":
            item["description"] = "为两艘船校准信标。在静音场景中编辑分支对白、Lua 小玩法、界面和双层动画。"
            item["descriptionEn"] = "Edit dialogue, a Lua tuning game, the HUD and a two-layer animator in a silent scene."
            beacon = STARTER + "assets/beacon.azurelevel"
            scene = json.loads(files[beacon])
            scene["nodes"] = [n for n in scene["nodes"] if "azure.audio-source" not in n.get("components", {})]
            files[beacon] = encoded_json(scene)
            for lua, line, count in (
                ("console", '        self:find("SFX"):try_audio_play()\n', 2),
                ("director", '    if phase ~= 0 then self:find("Voice"):try_audio_play() end\n', 1),
            ):
                script = STARTER + "assets/" + lua + ".lua"
                if files[script].count(line.encode()) != count:
                    raise ValueError("Review the template audio hooks: " + script)
                files[script] = files[script].replace(line.encode(), b"")
    files[name] = encoded_json(catalog)

    for level in ("courtyard", "destination"):
        name = f"assets_public/gameplay/assets/{level}.azurelevel"
        doc = json.loads(files[name])
        for node in doc["nodes"]:
            node.get("components", {}).pop("azure.audio-source", None)
        files[name] = encoded_json(doc)
    name = "assets_public/gameplay/assets/portal.lua"
    files[name] = replace_once(files[name].decode(), "        self:audio_play()\n", "").encode()
    name = "examples/visual-novel/assets/platform.azurelevel"
    scene = json.loads(files[name])
    scene["nodes"] = [node for node in scene["nodes"] if node["id"] not in {"signal-relay", "last-train"}]
    files[name] = encoded_json(scene)
    name = "examples/visual-novel/assets/story.azluadata"
    story = json.loads(files[name])
    for node in story["value"]["nodes"]:
        node.pop("audio", None)
    gallery = story["value"]["gallery"]
    gallery[:] = [item for item in gallery if item["id"] != "last-train-bgm"]
    files[name] = encoded_json(story)

    name = WORLD + "catalog.json"
    catalog = json.loads(files[name])
    catalog["worlds"] = [w for w in catalog["worlds"] if w["id"] in WORLDS]
    files[name] = encoded_json(catalog)


def check_catalogs(files):
    media = {"base": {}}
    for name, data in files.items():
        if PurePosixPath(name).suffix in BINARY_TYPES | {".gltf", ".svg"}:
            group = "studio-starter" if name.startswith(STARTER) else "base"
            media.setdefault(group, {})[name] = describe(data)["sha256"]
    for group, entries in media.items():
        if describe(encoded_json(dict(sorted(entries.items()))))["sha256"] != MEDIA_DIGESTS[group]:
            raise ValueError("Unreviewed media inventory: " + group)

    worlds = json.loads(files[WORLD + "catalog.json"])["worlds"]
    if len(worlds) != len(WORLDS) or {w["id"]: w["image"] for w in worlds} != WORLDS:
        raise ValueError("Unexpected studio light inventory")
    for world in worlds:
        key = world["id"]
        for relative, digest in ((world["image"], "sha256"), (f"previews/{key}.exr", "previewSha256"),
                                 (f"previews/{key}.png", "sphereSha256")):
            if world["license"] != "CC0-1.0" or describe(files[WORLD + relative])["sha256"] != world[digest]:
                raise ValueError("Unreviewed studio light: " + relative)

    catalog = json.loads(files["examples/project-templates.json"])
    ids = [t["id"] for t in catalog["templates"]]
    if (catalog["schemaVersion"] != 1 or len(ids) != len(set(ids))
            or not {"visual-novel", "narrative"} <= set(ids) <= TEMPLATES
            or ("studio-starter" in ids) != ("studio-starter" in media)
            or ("studio-starter" in ids) != any(n.startswith(STARTER) for n in files)):
        raise ValueError("Unexpected clean template catalog")
    for root in ["assets_public/gameplay", *("examples/" + key for key in ids)]:
        if root + "/project.azureproject" not in files:
            raise ValueError("Missing template: " + root)
        for name, content in files.items():
            if not name.startswith(root + "/") or PurePosixPath(name).suffix in BINARY_TYPES:
                continue
            for path in re.findall(r'''["']((?:assets|engine):/[^"'\n]+)["']''', content.decode()):
                local = path.replace("engine:/", "").replace("assets:/", root + "/assets/")
                if local not in files:
                    raise ValueError(f"Unresolved template path in {name}: {path}")


def committed_files(root, revision, profile=REVIEW):
    def git(*args, data=None):
        return subprocess.check_output(["git", "-C", str(root), *args], input=data)

    commit = git("rev-parse", "--verify", "--end-of-options", revision + "^{commit}").decode().strip()
    clean = profile == CLEAN
    required = CLEAN_INPUTS | CLEAN_SOURCE_ONLY if clean else REQUIRED
    directories = CLEAN_DIRS if clean else DIRECTORIES
    roots = sorted({p.split("/")[0] for p in required | directories.keys()})
    entries = {}
    for row in git("ls-tree", "-rlz", commit, "--", *roots).split(b"\0"):
        if not row:
            continue
        metadata, name = row.decode().split("\t", 1)
        include = (clean_selected(name) or name in CLEAN_SOURCE_ONLY) if clean else selected(name)
        if not include:
            continue
        mode, kind, object_id, size = metadata.split()
        if kind != "blob" or mode not in {"100644", "100755"}:
            raise ValueError("Expected a regular source file: " + name)
        entries[name] = (object_id, int(size))
    missing = required - entries.keys()
    if missing:
        raise ValueError("Missing source inputs: " + ", ".join(sorted(missing)))
    if sum(size for _, size in entries.values()) > (CLEAN_MAX_BYTES if clean else MAX_BYTES):
        raise ValueError("Source selection exceeds the review budget")

    request = "".join(key + "\n" for key, _ in entries.values()).encode()
    stream = io.BytesIO(git("cat-file", "--batch", data=request))
    files = {}
    for name, (key, size) in entries.items():
        if stream.readline().decode().strip() != f"{key} blob {size}":
            raise ValueError("Git object differs from the selected tree: " + name)
        data = stream.read(size)
        if stream.read(1) != b"\n":
            raise ValueError("Truncated source: " + name)
        if clean:
            files[name] = data
            continue
        if name == "examples/render-only/README.md":
            data = data.replace(b"](../../", b"](")
        files[ENTRY_POINTS.get(name, name)] = data

    if clean:
        clean_build(files)
        clean_templates(files)
        clean_docs(files)
        return commit, files

    # Preserve links to the shipped sources. References to the larger workspace
    # remain useful as paths, but cannot be opened in the standalone tree.
    def notice_link(match):
        label, target = match.groups()
        if target.decode().partition("#")[0] in files:
            return match[0]
        return label + b" ('" + target + b"')"

    notice = "THIRD_PARTY_NOTICES.md"
    files[notice] = re.sub(rb"\[([^]]+)\]\(((?:docs|third_party|assets_public)/[^)]+)\)", notice_link, files[notice])
    return commit, files


def describe(data):
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def manifest(commit, files, profile=REVIEW):
    report = {"schemaVersion": 1, "commit": commit,
              "files": {name: describe(files[name]) for name in sorted(files)}}
    if profile == CLEAN:
        directories = {}
        for name, data in sorted(files.items()):
            for parent in PurePosixPath(name).parents:
                counts = directories.setdefault(parent.as_posix(), {"files": 0, "bytes": 0})
                counts["files"] += 1
                counts["bytes"] += len(data)
        report.update(schemaVersion=2, profile=profile, bytes=directories["."]["bytes"],
                      fileCount=len(files), directories=directories)
    return report


LOCAL_CONTENT = re.compile(
    rb"\b[a-z]:[\\/]+(?:users|projects|tools)[\\/]|assets_private[\\/]|-----BEGIN [A-Z ]*PRIVATE KEY-----",
    re.IGNORECASE,
)


def check_source(name, data, entries):
    if name.endswith((".otf", ".ttf", ".ppm")):
        return
    if LOCAL_CONTENT.search(data):
        raise ValueError("Local path or private content in " + name)
    if not name.endswith(".md"):
        return
    # Review documents use inline, relative Markdown links.
    for target in re.findall(r"\]\(([^)\n]+)\)", data.decode("utf-8")):
        url = urlsplit(target)
        if url.scheme in ("https", "http", "mailto") or target.startswith("#"):
            continue
        local = posixpath.normpath(posixpath.join(posixpath.dirname(name), unquote(url.path)))
        if url.scheme or url.netloc or local not in entries:
            raise ValueError(f"Unresolved documentation link in {name}: {target}")


def clean_audit(name, data):
    suffix = PurePosixPath(name).suffix
    if suffix in BINARY_TYPES:
        signatures = {".png": b"\x89PNG\r\n\x1a\n", ".exr": b"v/1\x01", ".jpg": b"\xff\xd8",
                      ".otf": b"OTTO", ".ttf": b"\x00\x01\x00\x00", ".ppm": b"P", ".hdr": b"#?",
                      ".azlut": b"AZLUT001"}
        if not data.startswith(signatures[suffix]) or LOCAL_CONTENT.search(data):
            raise ValueError("Unexpected public asset or embedded private path: " + name)
        return
    try:
        text = data.decode("utf-8-sig")
    except UnicodeDecodeError as error:
        raise ValueError("Non-UTF-8 release source: " + name) from error
    # These are literal arguments in the quoting test and upstream font
    # tutorial. Scope exceptions to the specific file and exact strings.
    if name == "tests/ProcessRunnerTests.cpp":
        text = text.replace(r"C:\\path with spaces\\", "")
    if name == "third_party/imgui/imstb_truetype.h":
        text = re.sub(r"c:/windows/fonts/(?:times|arialbd)\.ttf", "", text)
    if "\0" in text or PRIVATE_TEXT.search(text) or LOCAL_CONTENT.search(data):
        raise ValueError("Local path, binary or private content in " + name)
    if suffix in {".json", ".azureproject"}:
        document = json.loads(text)
        if suffix == ".azureproject" and (
                not isinstance(document, dict) or document.get("mounts") != [{"name": "assets", "path": "assets"}]):
            raise ValueError("Unexpected external project mount: " + name)


def directory_files(path):
    def regular(item):
        info = item.lstat()
        if getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT or item.is_symlink():
            raise ValueError("Linked entry in source directory: " + str(item))
        return info

    regular(path)
    pending = [path]
    files = {}
    total = 0
    while pending:
        for item in pending.pop().iterdir():
            info = regular(item)
            name = item.relative_to(path).as_posix()
            if not portable_name(name):
                raise ValueError("Invalid source path: " + name)
            if stat.S_ISDIR(info.st_mode):
                if not any(item.iterdir()):
                    raise ValueError("Empty directory in source tree: " + name)
                pending.append(item)
                continue
            total += info.st_size
            if not stat.S_ISREG(info.st_mode) or total > CLEAN_MAX_BYTES + 2 * 1024 * 1024:
                raise ValueError("Invalid source directory inventory")
            files[name] = item.read_bytes()
    return files


def verify(path, profile=REVIEW):
    clean = profile == CLEAN
    index = CLEAN_MANIFEST if clean else MANIFEST
    if clean and isinstance(path, Path) and path.is_symlink():
        raise ValueError("Linked source input: " + str(path))
    if clean and isinstance(path, Path) and path.is_dir():
        files = directory_files(path)
    else:
        with ZipFile(path) as archive:
            names = archive.namelist()
            limit = CLEAN_MAX_BYTES + 2 * 1024 * 1024 if clean else MAX_BYTES + 1024 * 1024
            if (len(set(n.casefold() for n in names)) != len(names) or index not in names
                    or any(stat.S_IFMT(item.external_attr >> 16) not in (0, stat.S_IFREG)
                           for item in archive.infolist())
                    or sum(item.file_size for item in archive.infolist()) > limit):
                raise ValueError("Invalid source archive inventory")
            files = {name: archive.read(name) for name in names}
    if index not in files or len({n.casefold() for n in files}) != len(files):
        raise ValueError("Invalid source inventory")
    raw = files.pop(index)
    report = json.loads(raw)
    expected = CLEAN_INPUTS | GENERATED if clean else {ENTRY_POINTS.get(n, n) for n in REQUIRED}
    entries = set(files)
    if (not isinstance(report, dict) or not isinstance(report.get("commit"), str)
            or not re.fullmatch(r"[a-f0-9]{40}|[a-f0-9]{64}", report["commit"])
            or not expected <= entries or not isinstance(report.get("files"), dict)
            or set(report["files"]) != entries):
        raise ValueError("Source manifest does not match the archive")
    for name, data in files.items():
        if clean:
            if name not in GENERATED and not clean_selected(name):
                raise ValueError("Unexpected source entry: " + name)
            clean_audit(name, data)
        elif name not in expected and (name in ENTRY_POINTS or not selected(name)):
            raise ValueError("Unexpected source entry: " + name)
        if not clean or name.endswith(".md"):
            check_source(name, data, entries)
        if describe(data) != report["files"][name]:
            raise ValueError("Source content differs from manifest: " + name)
    if clean:
        check_catalogs(files)
    computed = manifest(report["commit"], files, profile)
    if report != computed or (clean and raw != encoded_json(computed)):
        raise ValueError("Invalid source manifest metadata")
    return report


def verify_revision(path, root, revision, profile=REVIEW):
    report = verify(path, profile)
    if report != manifest(*committed_files(root, revision, profile), profile):
        raise ValueError("Source archive differs from requested Git revision")
    return report


def package(root, output, revision="HEAD", profile=REVIEW):
    clean = profile == CLEAN
    directory = None
    if clean:
        if output.suffix.lower() != ".zip":
            output = output.with_name(output.name + ".zip")
        directory = output.with_suffix("")
        if directory.exists() or directory.is_symlink():
            raise FileExistsError(directory)
    if output.exists() or output.is_symlink():
        raise FileExistsError(output)
    commit, files = committed_files(root, revision, profile)
    report = manifest(commit, files, profile)
    if clean:
        files[CLEAN_MANIFEST] = encoded_json(report)
    else:
        files[MANIFEST] = (json.dumps(report, sort_keys=True, indent=2) + "\n").encode()
    stream = io.BytesIO()
    with ZipFile(stream, "w") as archive:
        for name, content in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, content, compress_type=ZIP_DEFLATED, compresslevel=9)
    verify(stream, profile)
    output.parent.mkdir(parents=True, exist_ok=True)
    if clean:
        # Publish only an audited tree. Refuse an existing destination, even
        # when it looks like a previous export or an empty user directory.
        with TemporaryDirectory(prefix="clean-source-", dir=output.parent) as stage:
            candidate = Path(stage) / "source"
            for name, data in files.items():
                path = candidate / name
                path.parent.mkdir(parents=True, exist_ok=True)
                with path.open("xb") as dest:
                    dest.write(data)
            verify(candidate, profile)
            with output.open("xb") as dest:
                dest.write(stream.getbuffer())
            candidate.rename(directory)
    else:
        with output.open("xb") as dest:
            dest.write(stream.getbuffer())
    return verify(output, profile)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", choices=(REVIEW, CLEAN), default=REVIEW,
                        help="clean-engine writes a standalone directory and a sibling ZIP")
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--output", type=Path)
    action.add_argument("--verify", type=Path)
    parser.add_argument("--revision", help="Git commit to export, or compare against during verification")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    result = args.verify or args.output
    if args.output:
        report = package(root, args.output, args.revision or "HEAD", args.profile)
        if args.profile == CLEAN and result.suffix.lower() != ".zip":
            result = result.with_name(result.name + ".zip")
    elif args.revision:
        report = verify_revision(args.verify, root, args.revision, args.profile)
    else:
        report = verify(args.verify, args.profile)
    info = {"commit": report["commit"], "files": len(report["files"])}
    if result.is_dir():
        info.update({"bytes": report["bytes"], "manifestSha256": describe((result / CLEAN_MANIFEST).read_bytes())["sha256"]})
    else:
        info.update(describe(result.read_bytes()))
    print(json.dumps(info))


if __name__ == "__main__":
    main()
