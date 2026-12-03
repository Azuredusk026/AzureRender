# 物理制作与独立模拟

> 文档类型：操作与开发参考
> 适用范围：编辑器、项目组件与运行时
> 日期：2026-10-10

## 制作流程

在大纲选择对象，从属性面板添加刚体组件。
物理制作区选择盒、球、胶囊或静态网格。
尺寸、运动类型及触发器在组件字段中配置。
模型比例与碰撞尺寸共同确定实际形状。

| 形状 | 参数与合法缩放 |
| --- | --- |
| `box` | `halfExtent` 乘各轴缩放的绝对值 |
| `sphere` | `radius`。各轴绝对缩放相等 |
| `capsule` | `radius` 和圆柱 `halfHeight`。X/Z 绝对缩放相等 |
| `mesh` | `mesh` 模型引用。静态实体，合法三角形 |

静态网格需先设置模型引用，再选择网格形状。
网格使用模型的实际三角形与对象变换。
静态网格可挂在场景或 Prefab 的子节点。
物理步按祖先与子节点的局部变换定位碰撞面。
层级中的非均匀缩放和旋转可以组合。
镜像缩放同时修正三角形绕序。
动态网格、网格触发器及蒙皮网格配置会被拒绝。

形状参数必须有限且大于零。
各轴绝对缩放至少为 `0.001`。
网格预算为一百万个非退化三角形。
非法配置在进入物理库前产生诊断。

## 场景交换导入

交换包可在顶层设置静态网格导入策略。

```json
{
  "collisionImport": {
    "mode": "staticMesh",
    "includeLayers": ["structure"],
    "excludeNodes": ["banner"]
  }
}
```

`includeLayers` 匹配源节点的 `layer` 字符串。
省略该列表时接受全部源层，空列表匹配零项。
`includeRoots` 用源节点 ID 选择整棵子树，根节点本身也在范围内。层和子树同时指定时取交集。
`excludeNodes` 排除指定绘制节点。`coveredNodes` 登记作者为避让已有碰撞而暂缓绑定的节点。实际重叠面积由表面覆盖检查给出。
这些筛选项用于自动生成的碰撞体。

已有本地编辑的导入关卡可以单独同步碰撞。先在挂载内的交换文件标记层或子树，再通过编辑器操作 `scene.collision-preview` 检查成员。
参数 `path` 指向原交换文件，可选的 `nodes` 数组将本次处理限定到指定源绘制节点。
预览返回各成员的源 ID、关卡节点、模型和分类，并按类别统计实例与唯一模型。
作者根据模型用途和既有覆盖决定入选范围。待决成员可以留在批次中查看。

使用同一组参数执行 `scene.collision-apply`。操作按原导入映射添加刚体，同时更新这些刚体的导入基线。
已有绑定和本地删除的节点保持原状。所选节点的模型引用变更或已删除的基线刚体会触发冲突。
新增刚体与当前场景一起接受形状验证，整批作为一次编辑事务提交，可撤销。保存并重开后可再次预览。

中庭后廊和聪音房间的批量制作工程位于 `assets_private/physics-authored-structure/atrium` 与 `assets_private/physics-authored-structure/room`。
两个工程分别保留门架代理和完整窗框模型。后廊的重叠绘制、待决门体等成员及房间窗前净空的实测结果见[批量碰撞验收](../acceptance/nr/evidence/2026-12-03/physics-batch-collision.json)。

自动绑定使用可见节点的完整模型和注册资产 ID。
带蒙皮、变形目标或动画的模型跳过自动绑定。
可在移动子树的源节点上设置 `static: false`。
动态刚体、运动学刚体和角色或动画控制节点的子树也会跳过。

作者可在节点的 `components` 中声明 `azure.rigid-body`。
该节点优先使用组件中的形状和模型引用。
省略策略或将 `mode` 设为 `none` 时，仅接收显式刚体。
网格代理的 `mesh` 使用项目资产引用，模型以米为单位。

在可见节点上保留原有的 `meshRef`。
同一节点的刚体组件可引用挂载路径或注册 ID。

```json
{
  "id": "door-frame",
  "meshRef": "frame-visual",
  "components": {
    "azure.rigid-body": {
      "type": "azure.rigid-body",
      "version": 3,
      "data": {"shape": "mesh", "mesh": "assets:/collision/frame.glb"}
    }
  }
}
```

在项目内刷新交换包后执行场景导入，再保存关卡。
同步命令与编辑器异步导入共用组件及几何校验。
关卡的 `sceneImports` 记录来源、策略与重导入基线。
导入遇到无效网格或本地编辑冲突时保留原文档。

本机中庭与聪音工程位于 `assets_private/physics-production/`。
中庭门架引用作者代理，聪音窗框引用完整模型。
两处刚体均由原绘制节点承载。
对应工程、模型标识与探针结果见[静态网格导入验收](../acceptance/nr/evidence/2026-12-03/physics-standard-scene-import.json)。

## 铰链制作

新建一个对象作为约束所有者，并添加铰链组件。
通过公共引用控件选择两个刚体端点。
至少一个端点使用动态刚体，端点均为实体。
局部锚点以各端点的对象原点为基准。

| 字段 | 解释 |
| --- | --- |
| `bodyA`、`bodyB` | 两个不同刚体对象的稳定标识 |
| `anchorA`、`anchorB` | 对象局部锚点，包含对象缩放 |
| `axis` | 创建约束时的世界旋转轴 |
| `normal` | 与旋转轴垂直的世界参考方向 |
| `minimumAngle`、`maximumAngle` | 角度限制，包含零且位于正负 180 度内 |

物理制作区的 X/Y/Z 按钮同时配置轴与参考方向。
相关字段通过一次组件事务完成修改。
非法轴或引用修改保持文档与历史。
运行中删除端点先释放约束，再释放刚体。

摆臂项目位于 `assets_public/physics_arm`。
旋转门项目位于 `assets_public/physics_door`。
两者使用相同组件与不同轴向、尺寸和角度限制。
项目可用编辑器打开并直接模拟。
在大纲双击运动部件，或选中后按 F 定位。

## 编辑、运行与模拟

工具栏提供 Play 与 Simulate。
Play 装配项目玩法、脚本与表现服务。
Simulate 装配物理，并保留编辑相机。
右键漂浮与方向控件在模拟期间可用。

暂停冻结物理，Step 推进一次六十分之一秒。
Stop 释放预览世界，并恢复编辑场景。
制作修改在编辑模式下通过公共事务执行。
启动失败保持文档与渲染设置的所有权。

View 菜单提供碰撞和铰链辅助显示策略。
盒、球、胶囊显示对应轮廓。
静态网格辅助显示模型包围盒。
实际网格碰撞使用完整三角形。

辅助线属于编辑叠加层。
模拟状态的辅助位置来自运行场景快照。
原生光标捕获由编辑相机拥有。
游戏输入服务按预览模式选择输入所有者。

## 公共接口与来源

| 入口 | 契约 |
| --- | --- |
| `preview.simulate` | 校验并启动独立模拟 |
| `preview.pause/resume/step/stop` | 共用预览生命周期 |
| `component.fields` | `type` 与 `values`。原子修改相关字段 |
| `PhysicsWorld::setMeshResolver` | 使用内容引用解析碰撞三角形 |
| `PhysicsWorld::validateScene` | 启动前校验形状、端点与运动类型 |
| `PhysicsWorld::hingeAngle` | 查询铰链当前角度 |

刚体组件版本为 3。
版本 1 迁移采用默认盒形状。
版本 2 迁移采用静态或动态模式。
运动学模式通过 `kinematic` 字段配置。
领域校验通过组件注册接入类型描述。
UI、自动工具与脚本共用合法类型和字段边界。
形状工厂独立于步进调度，并由物理世界管理资源。

预览生命周期参考 Hazel 的场景副本机制。
形状工厂参考 Fermion 的 Jolt 模块划分。
来源版本见[借鉴清单](../plans/hazel-fermion-manifest.json)。
采用内容为机制设计，代码使用本引擎的公共契约。

## 静态网格的表面覆盖

### 多来源联合装配

同一关卡可在一次编辑事务中装配多个交换包。先汇总全部来源中待绑定的可见节点，以现有网格刚体为参考，启用 `includePeers` 核对同批候选。根据作者选定的结构用途和实测重叠，为各包分别设置子树、排除项、保留项和显式代理。对每个交换包执行 `scene.collision-preview`，检查缺失映射、本地修改和预期绑定数。

以同一个 `EditService::version()` 为基线，为每个包建立独立请求 ID 的 `scene.collision-apply` 请求。通过 `EditService::executeBatch` 一次提交整组请求。任一请求被拒绝，前面请求的组件和导入基线一同回滚。提交成功后保存关卡，重开检查每个包的重复应用变更数为零。中央与上层的结构选择、既有代理覆盖和通路实测见[多来源装配验收](../acceptance/nr/evidence/2026-12-03/physics-central-upper.json)。

### 覆盖测量

在已打开的工程关卡中，调用只读命令 `scene.collision-coverage`。`nodes` 填入待核对的可见网格节点 ID，`references` 填入已安装静态网格刚体的节点 ID。两组都按当前关卡的模型引用和世界变换取面。同一节点可以同时提供可见网格和独立的作者代理。

每个源三角面单独计量。参考面与源面的法向夹角余弦绝对值须达到 0.99999，且参考面三个顶点到源平面的距离都须在容差内。将通过检查的参考面投影到源平面，取并集，再与源面相交。面积单位为平方米。逐实例面积之和会计入各实例自身的表面。

默认平面容差为 1 毫米。`strictCoveredM2` 使用指定容差与 1 微米中的较小值，`nearCoveredM2` 使用指定容差。两个值用于观察结果对容差的敏感程度。`residualFaceBounds` 包围所有含未覆盖区域的源面，范围可大于缺口本身。`untouchedFaces` 给出与参考面无正面积重叠的完整非退化原面序号。启用 `includePeers` 时，还会核对同批其他候选的可见网格；这些候选是否已经形成物理阻挡，须另行验证。

每组最多 256 个实例，输入总计最多 20 万个三角面，单模型主文件最多 32 MiB。每个源面最多核对 512 个近共面参考面。`workLimit` 默认一千万，最高五千万，计入空间索引遍历及多边形并集开销。超出限额时操作返回错误。

作者可将核准的完整原面保存在局部坐标的普通模型中，以原节点的 `azure.rigid-body` 引用该模型，再用 `scene.collision-preview` 和 `scene.collision-apply` 装配。保存重开后，分别用射线或球体扫掠验证实体阻挡，用角色或相机验证需要保留的通路。

后廊逐实例面积、恢复的原面、安装后的阻挡和聪音窗前通路见[表面覆盖验收](../acceptance/nr/evidence/2026-12-03/physics-surface-union.json)。

## 补齐作者代理

在工程关卡中选择已有显式静态网格代理的源绘制节点。调用 `scene.collision-residual-preview`，传入交换文件路径 `path` 和源节点 ID 数组 `nodes`。可用 `reserve` 指定本批中需要保留通路的源节点。导入策略中的 `excludeNodes`、`coveredNodes` 也会保留。检查各成员的状态、预计新增面积、三角形数和代表面。将原参数和预览返回的 `confirmation` 一并交给 `scene.collision-residual-apply`，再保存关卡。

参考集合包括关卡中已安装的静态网格和同批其他候选的可见面。每个源面在自身平面内减去参考面的投影并集。候选之间的重叠留给作者判定归属。三角化得到的顶点通过重心坐标映射回模型，沿用源面的绕序。每个新增三角面的世界面积至少为 0.00001 平方米，最短高至少为 0.25 毫米。任一子面过窄、局部转换后退化或面积校验失败时，整个源面的剩余区域留待核对。每批最多选 256 个节点，三角化最多产生 10 万面，新增模型合计最多 32 MiB。

更新在新目录创建普通 glTF 资产，将已有代理三角形与核准的剩余面写入同一模型。批内复用要求局部几何、原代理、可见模型与面选择一致。关卡在 `sceneImports` 的 `collisionOverrides` 中记录各节点生成资产的标识和指纹。交换源、原代理和其他消费者保留原引用。预览过期、代理遭本地修改或输入冲突时，重新检查来源和本地编辑。撤销恢复关卡引用，已发布资产可供重做。

面积、实际命中、通路和跨接缝测试分别记录在[剩余面代理验收](../acceptance/nr/evidence/2026-12-03/physics-residual-authoring.json)。

## 室内通行配置

结构网格使用 `azure.rigid-body` 第 3 版，形状为 `mesh`。
`mesh` 指向项目注册的模型，使用米制局部坐标。
源层筛选可批量绑定完整结构，开口处可在同一节点声明独立代理。
先预览再应用，保存重开后复核重复应用的变更数为零。

通行路线使用 `azure.character` 第 4 版的胶囊尺寸和中心偏移。
`radius` 为半径，`halfHeight` 为胶囊圆柱段的半高。
`centerOffset` 为角色原点到胶囊中心的竖直偏移。
台阶使用 `stepHeight`，镜头球扫使用相机自己的 `collisionRadius`。

[室内夹具](../../tests/fixtures/physics/interior.json)覆盖后廊、中央、上层、台阶、栏杆和墙柱。
[窗前夹具](../../tests/fixtures/physics/window-passage.json)使用有开口的作者代理。
两份夹具的 `exchange` 是场景交换内容，`models` 列出同目录的模型。
`probes` 记录覆盖面积比例、实体命中、净空与胶囊路线的预期结果。

将 `exchange` 保存为工程挂载内的 `.azuresceneexchange` 文件。
将清单中的模型复制到同目录，再从编辑器导入交换文件。
窗前样例的代理引用使用 `assets:/portal-frame.gltf`，模型放在 `assets` 挂载根目录。

控制配置可从夹具中的默认胶囊尺寸开始核对。
半径为 0.3 米，圆柱段半高为 0.6 米，中心偏移为 0 米。
使用目标工程实际的控制器尺寸，分别核对预期阻挡和预期通行。
表面覆盖以平方米计量，角色通行由物理步进独立验证。

定向入口为 `AzureEditor.SceneImportWorkflow`。
测试通过生产编辑服务导入、批量绑定、保存并重开两份夹具。

### Player 通行回放

`AzureSceneImportTests --export-original-collision <夹具> <输出目录>` 生成可打开的工程。
导出使用场景导入、碰撞批量应用、保存和重开操作。
工程以 `assets:/structure.azurelevel` 为启动关卡。
角色以脚底为原点，胶囊中心偏移为 0.9 米。

`tools/test_third_person_player.py` 接收 `--collision-project`、`--collision-route` 和 `--output`。
`--executable` 指向待验 Player。回放以每秒 60 步运行。
[室内路线](../../tests/fixtures/physics/interior-route.json)覆盖后廊、中央、踏阶和上层栏杆。
[窗前路线](../../tests/fixtures/physics/window-passage-route.json)覆盖往返净空和侧框阻挡。

逐帧报告记录角色位置、接地和跟随镜头状态。
两份路线都检查镜头收近、恢复和退出释放。
冷重开复跑前 30 帧，核对角色、镜头和关卡摘要。
共用 Release `4330fc8` 的运行记录见[双工程回放收据](../acceptance/nr/evidence/2026-12-03/physics-original-player-l2.json)。

## 运动学承载

动态与运动学模式互斥。
静态网格使用静态模式，盒形平台可选运动学。
脚本修改变换时，物理世界计算目标运动速度。
角色主动运动使用相对支撑面的速度。

水平与垂直运动均参与支撑检测。
旋转支撑速度由物理库按接触点提供。
旋转承载的专项设备验收待执行。
已验证场景见[平台跳跃](platformer-gameplay.md)。
