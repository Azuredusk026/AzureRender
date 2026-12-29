# Unity 多网格动画绑定

> 文档类型：架构说明
> 状态：生效
> 更新日期：2026-12-27
> 适用范围：Unity 控制器、Humanoid、变换与形变动画

[Unity 导入器](unity-import.md)按 Animator 实例解析控制器。
使用 Humanoid Avatar 的角色共用一个 glTF 模型和一份动画图。
其余渲染器各自输出模型和动画图，共享片段顺序、循环标记和时间范围。

## 绑定范围

[绑定模块](../../tools/importers/unity/unity_clip_bindings.py)从最近的 Animator 根节点收集渲染器。
查找在嵌套 Animator 处结束。
展开后的变换标识区分引用同一控制器的不同实例。
根节点使用空路径，子节点使用相对根节点的完整路径。
恢复工程中的 `path_0x…` 标识按 UTF-8 路径的 CRC32 匹配。
只有唯一匹配项可以绑定。

变换轨道沿用同一子树的节点顺序，供各模型的骨架采样。
形变属性按目标路径和 `SkinnedMeshRenderer` 的网格通道表解析。
曲线给出 `classID` 时，形变绑定要求其值为 `137`。
普通 `MeshRenderer` 可跟随动画图的时钟。

[动画编译器](../../tools/importers/unity/unity_animation.py)为每个实例解析一次控制器。
状态和图层按资源标识复用片段，变换采样器共享转换结果。
形变曲线保留源引用，写出目标模型时才合并关键帧。
显隐曲线通过 `AZURE_node_opacity` 采用阶梯采样。

## Humanoid 重定向

[骨架解析](../../tools/importers/unity/unity_humanoid.py)读取 Avatar 的人形骨骼表、手指表和变换路径。
语义名称、目标路径与轴索引共同确定关节。
关节旋转使用目标骨架的前后旋转、轴符号和正负限位。
目标缺少可选骨骼时，仅恒为零的肌肉轨道可视为中性。

采样保留源采样率、非整帧关键点和阶跃两侧。
躯干朝向由左右上臂及大腿的关节位置确定。
身体质心按骨骼质量加权，并用目标身高还原位移。
变换回髋骨的父空间后，局部旋转与平移进入原生动画通道。

手足目标按身体朝向和身高转换到角色空间。
清单的 `humanoid[].goalNodes` 标识目标节点。
骨骼遵循肌肉姿态，调用方可单独采样手足目标。
转换器沿用[仓库中的肌肉旋转算法](../../archive/endfield_native/humanoid_muscle_remap.py)，按文本属性名选择自由度。

[蒙皮调色板](../../tools/importers/unity/unity_skin.py)按关节和逆绑定矩阵去重。
不同网格使用不同绑定空间时，单位变换子节点继承同一关节的姿态。
各部件保留自己的材质槽、形变目标和显隐状态。
运行时通过关卡的 `azure.animator` 组件取得动画图。

## 片段时钟

多网格片段从零秒开始，结束时间取全部有效通道的最晚关键帧。
当 `m_StartTime` 为零或省略时，较晚的 `m_StopTime` 保留尾段停留时间。
导入器沿用源时间，不执行非零起点的区间裁切。
单网格沿用自身通道的时间范围。

原生采样器按 glTF 各通道的最早和最晚关键帧计算时间范围。
共享变换可以覆盖整个区间，纯形变片段按网格补足缺少的首尾端点。
延长区间时保持边界值，三次插值仅清零停留段一侧的切线。
片段内部保留源曲线的采样方式。
状态变速后，采样器按单精度时间再次合并同刻关键帧。
每组保留最后一个完整关键帧，并按速度缩放导数。

只有其他网格发生形变时，本模型保留原有形变权重。
导入器在网格或根节点上选择各片段均未写入的变换属性。
静止轨道使用该属性的原值，正时长片段仅写两个端点。
两处变换均被占用时，该模型的静止片段共用一个空子节点。

## 动画图与诊断

单层图和[多层图](animation-layers.md)的状态引用各自模型中的片段索引。
归一化退出时间和混合时长按源片段换算，目标偏移按目标片段换算。
基础层事件按共同时长校验，附加层只声明本模型实际写入的形变槽位。
同一角色只分发一次基础层事件。

未知路径、缺失形变、错误组件类型和不支持的属性保留来源诊断。
严格导入会拒绝这些诊断。
严格模式拒绝整个实例缺少有效曲线的片段。
普通模式可为有明确起止时间的片段保留时钟，同时记录 `clock-only-clip`。
同一路径的歧义绑定、非法关键帧和越界事件同样会阻止输出。

## 验证

[双网格夹具](../../tests/importers/unity/test_unity_rigs.py)使用仓库公开的三角形网格。
[人形夹具](../../tests/importers/unity/test_unity_avatar.py)把静态模型放在首位，后续角色的两个部件共享一个控制器。
[时段夹具](../../tests/importers/unity/test_unity_scenarios.py)覆盖两套图集、探针和可移动的预制体引用。
测试解码 glTF 缓冲，并核对同名形变、静止端点、层遮罩和事件。
[原有回归](../../tests/importers/unity/test_unity_import.py)覆盖单网格与其他导入契约。

在引擎根目录运行以下命令。
调度器将临时目录放在受管任务内。

```powershell
$run = python -B tools/artifact_cleanup.py --new-run unity-suite --planned-bytes 134217728
$name = Split-Path $run -Leaf
$python = (Resolve-Path "build/reinstall-environment/venv/Scripts/python.exe").Path
python -B D:/Projects/FYP-coordination/tools/dispatch.py run --owner A1 --task unity-suite --kind build --run $name --estimate 60 --timeout 145 --command $python -B -X utf8 -m unittest discover -s tests/importers/unity -p "test_*.py" -v
```

### 独立 Player 验收

[实机检查](../../tests/importers/unity/player_evidence.py)在固定机位采集渲染帧。
输入只包含一次窗口聚焦，角色由导出的启动状态驱动。
脚本逐帧核对运行时与绘制端的片段和时间。
同一对截图须同时具有关节局部转动、蒙皮顶点位移和像素变化。

公开人形夹具先按一个和两个工作进程分别导出。
脚本逐文件复核 SHA-256，结果写入 `public/exports.json`。
已有项目通过 `--project` 指定入口，替换 `--fixture`。
多角色项目用 `--resource` 指定清单中的角色资源。

```powershell
$run = python -B tools/artifact_cleanup.py --new-run unity-pose --planned-bytes 268435456
$name = Split-Path $run -Leaf
$python = (Resolve-Path "build/reinstall-environment/venv/Scripts/python.exe").Path
$dispatch = "D:/Projects/FYP-coordination/tools/dispatch.py"
python -B $dispatch run --owner A1 --task unity-pose --kind gpu --run $name --estimate 120 --timeout 145 --command $python -B -X utf8 tests/importers/unity/player_evidence.py --player build/ninja-msvc-release/AzurePlayer.exe --output "$run/live" --fixture
```

`live/evidence.json` 记录播放样本、各关节的最大转角和对照帧。
`live/capture/` 保存 Player 直接输出的 PNG。
`live/pose-frames.jsonl` 保存逐帧模型矩阵和姿态。
项目来自其他受管任务时，新建任务须登记 `--input-run`。

### 双网格时钟

从 `tests/importers/unity/test_unity_rigs.py` 导入 `RigFixture`。
将空的任务子目录传给 `RigFixture(root).compile()`。
启动项目位于 `root/out/project.azureproject`。

| 片段 | 左网格 | 右网格 | 事件 |
| --- | --- | --- | --- |
| `Hold` | 0.5 秒达到 25%，保持到 2 秒 | 2 秒达到 80% | 1.75 秒触发 `pulse` |
| `Lift` | 保持 15% 默认权重 | 3 秒达到 60% | 2.5 秒触发 `settle` |

表中数值为单片段权重，时间均为片段内秒数。
检查完 `pulse` 后，向两侧组件设置相同的 `lift` 布尔参数。
转场混合用时 0.4 秒，目标从 0.75 秒开始采样。
