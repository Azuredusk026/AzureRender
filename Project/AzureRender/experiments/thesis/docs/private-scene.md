# 本机私有角色画质检查

本机 QA 使用莱万汀静态资源。
[资源约定](../../../assets_private/README.md)限定了私有输入的使用范围。
转换文件、清单及画面保留在本机受管任务内。
公开程序包、离线回放和论文计时均排除该场景。

## 加载方法

在 `experiments/thesis` 下执行以下命令。
`$run` 指向已有构建和预算记录的受管任务绝对目录。
[转换器](../tools/private_scene.py)读取本地 `laevat_static_textured.glb`，拒绝覆盖已有输出。
输入缺失时使用 [Fox](scenes.md) 公开演示。

```powershell
python -B tools/private_scene.py $run
$env:THESIS_PRIVATE_SCENE = "$run/local/private.scene"
try {
    & "$run/build/AzureThesisDemo.exe"
} finally {
    Remove-Item Env:THESIS_PRIVATE_SCENE
}
```

在实时预览中按 F 切换至私有角色，按空格定格。
单击发束或衣领放大，按 O 观察内轮廓变化。
按 V 核对法线、深度和轮廓遮罩。
本机展示需要遵守[资源声明](../../../THIRD_PARTY_NOTICES.md)。

## 机位与效果

角色保持静态姿态，转台绕 Y 轴旋转。
正交相机从正 Z 方向观察，中心为 (0, 1.21, 0.045) 米。
坐标统一缩放 4.25 倍，垂直视野约 0.51 米。
清单 `local/private.json` 记录来源摘要、机位与批次。

画面保留头肩范围的七个批次，略过视野下方网格与两张阴影卡片。
采用不透明基础色、顶点法线、三档光照及边缘光。
几何外壳全程关闭。原工程专用材质和阴影效果未接入。
