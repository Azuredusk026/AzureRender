# 角色材质细节验收

验证范围为版本 2 的角色表面描述、原生材质上传和网格着色。
参数和使用条件见[角色材质配置](../runtime/character-material-profile.md)。
本机记录目录为 `build/runs/20261228-135159-a2-window-hud-npr-c5567f/`。

## 发布与读取

| 项目 | 结果 |
| --- | --- |
| 导入 | 9 项检查通过。发丝弧光和软影显式启用，缺省沿用原有材质 |
| 描述文件 | 侧载材质 9 份，glTF 内嵌材质 62 份，共 51 份皮肤、17 份衣料、3 份发丝 |
| 原生契约 | 调度 15229 通过 `AzureRender.CharacterRepair`，覆盖材质读取、参数界限、上传及互斥字段 |
| 场景采样 | 调度 15253 采用上述材质和常驻窗景，完成 90 帧采样 |

导入结果见 `import-handoff-npr.txt`。材质清点和原生结果分别见
`wear-preflight-schemas.json`、`native-wear-npr-release.xml`。
首次构造的测试材质缺少启用标记。补齐标记后重新编译并通过。
`post-sky-control-source.json` 记录材质实现、着色器与测试文件的摘要。

## 画面对照范围

`native-views-1-prepared.json` 记录实际输入，`native-views-1-grade.json` 记录四时段区域采样。
这组画面同时启用了多项参数，只用于检查装载、切换和可见结果。
日间桌面和日落间接光需要独立对照。调度 15268、15279 的冷启动均触及时限。
对照时保留相机、光照、时钟和几何，只改变待测参数，并分别检查发束、皮肤和衣料。
