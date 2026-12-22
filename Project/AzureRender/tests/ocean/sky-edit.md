# 海天分镜验片

在引擎根目录使用项目虚拟环境。采集需要 Release 版 AzurePlayer，编码需要 FFmpeg 或 `imageio_ffmpeg`。
点评页和验片使用 OpenCV、NumPy 与 Pillow。
所有片段均以 1920 × 1080 原生分辨率绘制。

## 采集和剪辑

在[任务目录](../../docs/development/artifact-retention.md)内按镜头分批执行。
以下命令中的 `$run` 为任务目录，`$shot` 为表中一个镜头的标识。
采集、编码、拼接和验片分别使用项目的 GPU 与重测调度。

```powershell
python -B tools/ocean_showcase.py --run "$run" --capture $shot
python -B tools/ocean_showcase.py --run "$run" --encode $shot
```

[采集工具](../../tools/ocean_showcase.py)在 `showcase/<镜头>/project` 生成隔离工程。
默认按当前关卡生成风化礁石。复用已生成的近岸工程时，在采集命令中加 `--coast` 和工程目录。
该选项同时采用指定工程的关卡参数。复拍前核对主风向、岸线方位和模型摘要。
可通过 `--player` 和 `--resources` 分别指定播放器和资源根。

每个镜头的 `inputs.json` 记录播放器、工程和资产的 SHA-256。
采集后和编码前再次核对工程与资产。工程输入发生变化时，在新目录复拍。
工具检查渲染分辨率、帧数、通道、机位、脚本、轨迹和退出时的资源计数。

PNG 默认使用四个写入线程，可通过 `AZURERENDER_CAPTURE_WRITERS` 指定 1 至 4 个线程。
编码前检查 PNG 序号和文件大小。编码时裁去预热区，保留完整的有效帧。
各镜头生成 `showcase/<镜头>/clip.mp4`。保留源片用于叠化验片。

```powershell
python -B tools/ocean_showcase.py --run "$run" --assemble
python -B tools/ocean_showcase.py --run "$run" --assemble-sea
python -B tools/ocean_showcase.py --run "$run" --assemble-coast
```

| 影片 | 组成 | 帧率 | 总帧数 | 时长 |
| --- | --- | ---: | ---: | ---: |
| `ocean-sky.mp4` | 海天五镜 | 30 | 1440 | 48 秒 |
| `fft-sky.mp4` | 晨浪、云隙光、浮标、日落至暮光 | 30 | 1080 | 36 秒 |
| `ocean-coast.mp4` | 近岸四段连续运镜 | 60 | 1380 | 23 秒 |

## 验片命令

每次传入一部影片。默认九镜布局为 1440 帧，保留既有验片入口。
以下示例从 `showcase` 目录读取成片和源片。

```powershell
python -B tests/ocean/test_sky_edit.py
python -B tests/ocean/test_showcase.py
python -B tests/ocean/check_sky_edit.py nine-shots.mp4
$s = Join-Path $run showcase
python -B tests/ocean/check_sky_edit.py "$s/ocean-sky.mp4" --layout five --clips "$s/dawn/clip.mp4" "$s/beams/clip.mp4" "$s/buoy/clip.mp4" "$s/coast/clip.mp4" "$s/sunset/clip.mp4"
python -B tests/ocean/check_sky_edit.py "$s/fft-sky.mp4" --layout sea --clips "$s/dawn/clip.mp4" "$s/beams/clip.mp4" "$s/buoy/clip.mp4" "$s/sunset/clip.mp4"
python -B tests/ocean/check_dusk_stability.py "$s/ocean-sky.mp4"
python -B tests/ocean/check_dusk_stability.py "$s/coast/clip.mp4" --coast-clip
```

## 五镜时间轴

帧号从零起算。相邻片段重叠 18 帧，剪辑点位于第 8、17、25 和 37 秒。日落和暮光共用一个连续片段。

| 分镜 | 标识 | 成片帧号 | 预热帧数 | 片段帧数 |
| --- | --- | ---: | ---: | ---: |
| 晨浪 | `dawn` | 0–248 | 25 | 249 |
| 云隙远海 | `beams` | 231–518 | 10 | 288 |
| 浮标 | `buoy` | 501–758 | 10 | 258 |
| 潮汐岬 | `coast` | 741–1118 | 38 | 378 |
| 日落至暮光 | `sunset` | 1101–1439 | 10 | 339 |

独立远海片复用前三镜，日落至暮光位于第 741 至 1079 帧。
两版均由太阳时钟将太阳高度角从 1.65 度连续推进至负 6.1 度。

## 近岸运镜

每段预热 24 帧。场景相机沿脚本轨迹运动，分镜之间直接切换。
拼接保留原始视频流，检查全部时间戳和重复帧。

| 分镜 | 标识 | 开始时间 | 成片帧号 |
| --- | --- | ---: | ---: |
| 岬角全景 | `wide` | 0 秒 | 0–329 |
| 礁石近景 | `rock` | 5.5 秒 | 330–719 |
| 浅滩碎石 | `foam` | 12 秒 | 720–1049 |
| 低机位浪涌 | `tide` | 17.5 秒 | 1050–1379 |

## 同机位对照与点评

基准片使用相同的潮汐岬固定相机、模拟时间和 38 帧预热。
传入已裁去预热区的 378 帧视频，以 30 帧每秒输出对照。
未准备基准片时可只执行 `--page`。

```powershell
python -B tools/ocean_review.py --run "$run" --compare "$baseline"
python -B tools/ocean_review.py --run "$run" --page
```

[点评工具](../../tools/ocean_review.py)将基准放在左列，当前版本放在右列。
上排显示全景，下排从像素坐标 (80, 352) 开始截取 960 × 540 的区域。
程序逐帧核对两列局部图像和源片，标签区域除外。
文字默认使用微软雅黑粗体，可用 `--font` 指定中文字体文件。

在同一目录保留 `Ocean-review.html`、`stills` 和成片 MP4。
打开网页后用空格播放，方向键逐帧查看，M 键记录影片、分镜、时间码和帧号。
时间码依次标注分、秒和帧。点评保存在本机浏览器，也可导出文本。

## 检查范围

全片上半幅相邻帧的灰度绝对差均值须小于 20 色阶。
天空主镜头的稳定段须小于 6 色阶。
稳定段扣除交叠和首尾渐变区间。
五镜和独立远海片检查晨浪、云隙远海和日落至暮光。
九镜布局检查日出、云隙、正午、日落和暮光。

提供 `--clips` 时按时间顺序传入裁去预热帧的独立片段。
程序核对源片长度，按第 k 帧混合权重 k/18 逐帧重建交叠画面。
源片和成片均缩至 240 × 135，三通道绝对差均值上限为 4 色阶。
缩小尺寸用于抑制独立编码造成的局部误差。
仅提供成片时，报告中的 `comparedClips` 为假。

晨浪、云隙远海和浮标使用[波面纹理检查](check_showcase_motion.py)。
测区左上角为 (96, 550)，宽 1728 像素，高 512 像素。
测区必须同时出现有纹理的区块和亮度高于 155 的像素。
报告记录方向一致区块的占比和连续帧占用次数。
这两项受视角、光线和泡沫面积影响，须结合同机位画面解释。

## 五镜成片局部检查

在引擎目录运行 `python -B tests/ocean/check_dusk_stability.py 影片路径`。程序按五镜时间轴检查潮汐岬和日落至暮光，输出 JSON。测区与这两处固定机位绑定，更换机位时需要重新标定。

潮汐岬在外海、中段和礁口取三片波面。每隔三帧估计一次光流，每片共 109 对。
以画面右下方的岸线法向为正，保留位移在 0.38 至 34 像素之间的样本。
各处向岸样本均应超过一半，逐对位移中位数的中位数应为正。

每个移动像素按单位方向参与平均。三处平均方向两两夹角的最大值须在 45 度以内。
光流描述表观纹理运动，水位传播时延由 [GPU 断面](shore-propagation.md)另测。

使用 `--coast-clip` 时只检查裁去预热区的 378 帧固定近岸源片。
取源片第 24 至 351 帧，每隔 3 帧计算一次表观运动。
以下区域采用左闭右开像素坐标，原点为画面左上角。

| 区域 | 横坐标 | 纵坐标 | 用途 |
| --- | --- | --- | --- |
| `outer` | 70–550 | 324–422 | 外海参考方向 |
| `inner` | 50–585 | 452–588 | 长波与浅水交接 |
| `inlet` | 604–855 | 590–687 | 两组礁石之间的水面 |
| `wash` | 710–892 | 750–896 | 冲滩、退水与湿沙 |

`over45` 和 `over90` 统计每对画面中局部方向与外海夹角超过相应度数的次数。
两区同时具有可辨方向时才计入 `comparedPairs`。
冲滩带允许退水反向或沙面露出。该区单列有效帧对，保留统计供目审。
整段平均角度的判定使用外海、中段和礁口。

日落段分别检查日轮局部峰值和旁侧光晕均值，相邻帧变化上限为 15 和 6 色阶。日落后逐行计算亮度变化，扣除区域共同变化后的峰值上限为 1.5 色阶。云区高频对比度的最低值作为目审参考。

暮光末段按横纵各两像素的间距采样，统计高于局部背景 14 色阶的星点。画面中应有可见星点，最大连通区域上限为 10 个采样点。天空上、中、下三个采样带应满足蓝通道均值高于绿通道、绿通道均值高于红通道。地平线附近独立记录余晖颜色。
