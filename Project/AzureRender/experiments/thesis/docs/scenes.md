# 公开场景转换与核验

在 `experiments/thesis` 目录运行以下命令。
`$run` 指向引擎的受管任务绝对路径。
首次获取需要 GitHub API 与 curl。
离线复算沿用同一输入目录，省略 `--download`。

```powershell
python -B tools/scene_pack.py "$run/assets" "$run/build/scenes" --download
$env:THESIS_ASSETS = "$run/assets"
python -B -m unittest discover -s tests -p test_scene_pack.py -v
```

[转换器](../tools/scene_pack.py)只接受清单锁定的输入。
源文件按上游目录保存在 `assets/<模型名>/`。
下载中断时，重新执行同一命令可续传。
输入 SHA-256 不符时，核对上游版本并使用新目录重试。
转换器在本机使用 Python 3.11、NumPy 2.4.6 和 Pillow 13.0.0。
运行时读取场景包，无需 Python。

## Flight Helmet

[固定版本](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/6927e3f720516e33929f0361d564a2c075f4b3d2/Models/FlightHelmet)由 Gary Hsu 转换。
[许可声明](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/6927e3f720516e33929f0361d564a2c075f4b3d2/Models/FlightHelmet/LICENSE.md)指定模型与贴图采用 CC0 1.0。
元文档采用 CC BY 4.0，许可范围排除标识及商标。

`helmet.scene` 保留五个非透射网格，排除透射镜片 `Lenses_low`。
共计 54,956 个顶点和 93,986 个三角形。
软管与橡胶木材批次共用同一基础色源图。
四张源图按材质映射成五层 1024 × 1024 的不透明 sRGB 纹理。
场景使用原始顶点法线与 UV，整体居中并等比缩放。
正交相机从正 Z 方向观察，Y 轴向上。

`helmet.json` 保存来源、版本、许可、输入摘要、镜头、光照及绘制批次。
在上述环境复算的场景 SHA-256 为
`40ca7dc6cfb3cb2d5f76b1a86cd769c2ad4338be27a0accd0d6836c62991bfd1`。
[场景测试](../tests/test_scene_pack.py)检查法线、批次、缩放和摘要。
缺少基础色时，诊断包含网格名和贴图路径。

## 场景包格式

桌面与 Android 读取同一份小端二进制文件。
文件头按顺序写入八个无符号 32 位整数。
字段依次为魔数 `0x31505946`、版本 1、帧数、每帧顶点数、
索引总数、批次数、纹理边长及保留值 0。

文件头后依次写入每批索引数、全局索引、分层 RGBA8 纹理及各帧顶点。
计数和索引采用无符号 32 位整数。
每个顶点依次含位置、单位法线、UV 和纹理层，共九个 32 位浮点数。
每帧共用相同索引与纹理。
