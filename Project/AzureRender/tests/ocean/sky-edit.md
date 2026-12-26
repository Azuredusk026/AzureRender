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
分镜生成 `showcase/<镜头>/clip.mp4`。保留源片用于叠化验片。
固定机位的整轮浪直接生成 `showcase/reef.mp4` 和 `showcase/channels.mp4`。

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
| `coast-cycle.mp4` | 四段运镜与低机位整轮浪 | 60 | 1920 | 32 秒 |
| `reef.mp4` | 低机位整轮浪 | 60 | 540 | 9 秒 |
| `channels.mp4` | 俯视整轮浪 | 60 | 540 | 9 秒 |
| `reef-compare.mp4` | 同机位关闭和开启礁石阻流 | 60 | 540 | 9 秒 |
| `underwater.mp4` | 浮标下的观测站 | 60 | 1440 | 24 秒 |

## 流式采集

五镜与独立远海可以在生成 PNG 的同时编码。每个镜头只执行一次 `--stream`。
以下命令中的 `$shot` 依次取 `dawn`、`beams`、`buoy`、`coast` 和 `sunset`。
全部镜头完成后，使用上文的 `--assemble` 和 `--assemble-sea` 拼接。

```powershell
$python = "build/reinstall-environment/venv/Scripts/python.exe"
$player = "build/ninja-msvc-release/AzurePlayer.exe"
& $python -B tools/ocean_showcase.py --run $run --stream $shot --player $player
```

[流式读取器](../../tools/stream_capture.py)只使用本次新建的帧目录。
它设置四个写入线程和[零压缩 PNG](../../docs/reference.md#png-序列)，按序核对文件尾、尺寸、通道和 CRC。
每个分镜保留首、中、末三张原图。其他原图写入管道后释放，逐帧摘要见 `png-sha256.json`。
需要全部原图时使用 `--capture` 和 `--encode`。

Player 的墙钟帧率上限为 18，固定步长与视频时间戳仍采用镜头帧率。
每 0.2 秒抽查一次待编码原图占用，保留的关键帧单独计入任务预算。
积压超过 128 MiB、连续 40 秒没有进展或编码失败时终止任务。
排查 `player.log`、`encode.log` 和 `spool.json` 后在新目录复拍。

## 连续下潜

[观测站录制](../../tools/observatory_film.py)在独立副本中指定水下关卡。
Player 与着色器目录应同级。请使用支持 `-enc_time_base demux` 的 FFmpeg。
下例使用已就绪的受管任务目录。短试拍可给首条命令加 `--pilot --name pilot`。

```powershell
$python = "build/reinstall-environment/venv/Scripts/python.exe"
$player = "build/ninja-msvc-release/AzurePlayer.exe"
& $python -B tools/observatory_film.py $run --player $player --producer-rate 16
if ($LASTEXITCODE) { throw "影片采集失败" }
foreach ($parity in 0,1) {
    & $python -B tests/ocean/capture_waterline.py $run --player $player --parity $parity
    if ($LASTEXITCODE) { throw "穿水复拍失败 $parity" }
}
& $python -B tests/ocean/check_film.py "$run/film" --waterline "$run/waterline"
```

需要分开处理时，向同一命令依次传入 `--phase prepare`、`--phase record` 和 `--phase verify`。
准备时保存工程、运行库、Player 和着色器摘要。验片前再次逐项核对输入和录制记录。
单次录制完成时写出 `take.json`。录制中断后换一个 `--name`，重新准备工程并从头录制。
`--producer-rate` 指定每秒输出的原图数量上限，范围为 1 至 18。

单次运行预热 36 帧，再按每秒 60 步连续采集 1,440 帧。
输出为 `film/underwater.mp4`，H.264、BT.709、YUV 4:2:0，无音轨。
模拟帧和正片帧从零开始计数。运行报告中的 `frame` 字段从 1 开始。
和正片第 241 帧对应的模拟帧为 277，运行报告帧号为 278。

[验片程序](check_film.py)核对实际解码时间戳、轨迹、画面亮度和 22 张关键原图。
缩图的平均灰度须在 8 至 245 之间。灰度达到 250 的像素占比须小于 15%。
相邻缩图的 RGB 平均绝对差须小于 50。编码后与原图的同帧平均差须小于 7。
独立采集的 13 帧正常画面要求与原图逐像素相同。
[对照脚本](capture_variants.py)沿同一条航线从首帧启动。用 `CONTROL_FRAMES` 指定以下模拟帧。

```text
36 150 277 528 800 876 934 1014 1086 1140 1164 1390 1474
```

相机从静止起步，按相邻三个位置核对加速度，正片峰值低于 12 米每二次方秒。
相机通过平均水面上下各半米的时间不超过半秒。进入这一范围后，须在 1.3 秒内潜至两米。
[穿水检查](check_water.py)另按变形波面统计浸没像素。
下潜时只穿过一次。浸没比例在 2% 至 98% 之间的时长不超过 0.3 秒。

[穿水复拍](capture_waterline.py)按奇偶帧分组，记录水面分类和浮标的自发光标记。
第 268 至 288 帧使用原生画幅，机位与正片相同。
传入 `--waterline` 可区分[护圈暗槽与水面黑缝](shoreline-sampling.md#开放海面)。
省略此项时，验片程序检查整幅画面，护圈内的暗槽也计入跨度。

片尾斜仰拍至少持续 1.5 秒。视轴偏离天顶 5° 以上。
上边中心位于平面折射锥内，下边中心位于锥外，两处距临界角均超过 5°。
用 `--interface` 检查第 1474 帧的原图与界面诊断。若目录还含第 1390 帧，一并检查。

诊断图用绿通道与红通道的差值划分区域。大于 70 表示透射，小于 −70 表示全反射。
斜仰拍时，透射区占画幅的 20% 至 75%，全反射区占比超过 20%。
上边透射占 8% 至 95%，其余三边各低于 45%。透射区最大连通分量占比超过 60%。
每行直接相邻的透射和全反射平均交替两次以上。透射区的亮度中位数高于反射区。

亮度按八位 RGB 的 0.2126、0.7152、0.0722 权重计算。
复核完整窗口的单帧时，四边透射占比均小于 3%。折射区占画幅的 14% 至 45%，全反射区覆盖半幅以上。
最大透射连通区占透射区的 95% 以上。透射区亮度中位数须超出全反射区 30 个灰阶。

复拍 `interface` 和 `no-links` 时，使用相同的第 1390 和 1474 帧。
`no-links` 只去掉链环网格绑定，保留系泊、脚本和动画。
向验片程序同时传入 `--interface` 与 `--no-links`，检查窗内有无错位的链环轮廓。

透射区内蓝色通道低于 48 的区域向内收缩 12 像素，避开前景和窗沿。
任一通道相差超过 24 级的像素记为变化。真实前景须有 100 个以上变化像素。
窗内变化像素少于 0.02%，最大连通区少于 45 像素。

`contact` 只关闭接触白沫。`school` 在副本中去掉鱼群脚本与鱼体实例。
`meadow` 只去掉海草。对照保留模型资源，并逐帧核对其余节点的动画时间。

在正式录制前检查标板透射和穿水。每组都在工程副本中操作。

```powershell
& $python -B tests/ocean/capture_water.py $run markers lagoon --player $player --resources $run
& $python -B tests/ocean/capture_water.py $run down rise wave --player $player --resources $run
```

`markers` 采用默认介质，`lagoon` 采用观测站基础吸收和散射系数。
两个副本仅保留均匀介质，关闭调色、抗锯齿和辉光。三组标板均测量中心四乘四像素的中位数。
15 米处的红光透射率在默认介质中低于 2%，在浅海中为 7% 至 9%。

[固定机位](../../tools/observatory_views.py)包括六个礁区近景和三个可选的水下视角。
`mooring` 侧看锚链，`links` 近看锚座，`window` 仰拍斯涅尔窗。
[近景采集](capture_details.py)在副本中替换相机脚本与位姿，保留灯光、浮力与生物动画。
每个机位独立运行，采集和组装使用同一 Player、工程与着色器。

```powershell
foreach ($view in 'mooring','links','window','garden','rock','shell','gully','camera','shoal') {
    & $python -B tests/ocean/capture_details.py $run --player $player --view $view
    if ($LASTEXITCODE) { throw "近景采集失败 $view" }
}
```

指定 `--motion` 可按已拍摄的近景生成六秒视频。
Player 从关卡起点运行。通常保留静帧前后三秒。前段不足三秒时从第零帧保留。

工具按每秒 60 帧验证时间戳和原图，并核对参考帧的原生像素。
例如鱼群影片位于 `closeups/shoal-motion/shoal.mp4`。

按批次执行时，为同一个机位依次传入 `--motion prepare`、`--motion record` 和 `--motion verify`。
每步独立调度。录制保存影片与输入摘要，验片时再次核对程序、工程和原图。

`--producer-rate` 控制每秒输出的原图数量，取值为 1 至 18。模拟与编码保持每秒 60 帧。

```powershell
$view = "gully"
$rate = 8
foreach ($phase in 'prepare','record','verify') {
    & $python -B tests/ocean/capture_details.py $run --player $player --view $view --motion $phase --producer-rate $rate
    if ($LASTEXITCODE) { throw "近景拍摄失败 $view $phase" }
}
```

制作[离线验片页](../../tools/observatory_review.py)时，按[礁区验收](../../docs/acceptance/ocean/2026-12-25-reef-observatory.md)准备以下输入。
对照组共用同一个 Player 和同一份工程。复用受管任务时登记输入引用。

| 参数 | 内容 |
| --- | --- |
| `$controls/compare` | 正常投影、关灯、仅表面、无投影、全分辨率、焦散、海雪、悬沙、镜头、接触白沫、海草和鱼群对照。另含 `boundary`、`transmission`、`shafts`、`particles`、`flux`、`interface` 诊断及 `no-links` 对照 |
| `$controls/axis` | 同轴第 88 帧的 `unlit`、`surface`、`snow` 和 `shadow` |
| `$controls/air-lab`、`$controls/water-markers` | 独立雾室和默认介质标板 |
| `$controls/water-lagoon` | 可选的浅海标板，含 2、7、15 米的读数及校验记录 |
| `$paths` | `paths` 诊断目录，含模拟第 876 帧 |
| `$buoys` | 独立机位的浮标材质参考图 `buoy-old.png`、`buoy-flat.png`、`buoy-new.png` |
| `$coast` | 已生成风化礁石的近岸工程副本 |
| `$run/closeups` | 可选的六个礁区机位，可附加锚链、锚座或斯涅尔窗。每个机位含相机记录、工程副本与原图校验值 |

```powershell
& $python -B tests/ocean/check_film.py "$run/film" --baseline "$controls/compare/shadow" --interface "$controls/compare/interface" --no-links "$controls/compare/no-links" --waterline "$run/waterline"
& $python -B tools/observatory_review.py $run --movie "$run/film" --controls $controls --paths $paths --buoys $buoys --coast $coast --closeups "$run/closeups"
```

加入 `--previous $previous` 可将上一轮验片页的九张关键原图与本次下潜配对。
工具检查画幅、时基、帧号和每张原图的 SHA-256，验片页的“前后对照”按正片时间码切换画面。
两版相机沿各自的航线运行。
从关键画面打开下潜对照时，提前一秒播放。锚链与斯涅尔窗对照从固定机位的片头播放。

加入 `--paired $run` 可附带并排影片。下潜对照按同一时间码配对。
锚链和斯涅尔窗的对照使用相同的固定机位、运行库和着色器。
[并排输出](compare_dives.py)保留两张完整画面各自的宽高比，输出 1920 × 656、每秒 60 帧的影片。
编码按每秒 60 帧写入时间码，核对容器总时长、平均帧率及每一帧的解码时间。
每段对照在同名 JSON 中记录两个来源的摘要、画幅、帧数和解码校验值。

`$previous` 指向上一轮验片目录，`$reference` 指向该版工程副本。
工具核对 `Observatory.json` 中的 `sourceProject` 后，在拍摄目录内准备独立副本。
先在当前工程完成同名近景和六秒短片。分批拍摄时沿用相同的机位和输出目录。

```powershell
& $python -B tests/ocean/compare_dives.py $run --previous $previous --movie "$run/film"
foreach ($view in 'mooring','window') {
    $options = @('--name','previous-closeups','--view',$view,'--player',$player,
                 '--previous',$previous,'--reference-project',$reference)
    & $python -B tests/ocean/capture_details.py $run @options
    if ($LASTEXITCODE) { throw "参照近景采集失败 $view" }
    & $python -B tests/ocean/capture_details.py $run @options --motion --producer-rate 12
    if ($LASTEXITCODE) { throw "参照短片录制失败 $view" }
    & $python -B tests/ocean/compare_dives.py $run --previous $previous --view $view
    if ($LASTEXITCODE) { throw "对照短片输出失败 $view" }
}
```

默认字体为 Windows 的 `msyhbd.ttc`。使用其他中文字体时通过 `--font` 指定字体文件。
主片使用 `paired.mp4`，固定机位使用 `paired-mooring.mp4` 与 `paired-window.mp4`。

加入 `--showcase "$run/showcase"` 可一并核对两部海天影片和同名 JSON。
省略 `--closeups` 时隐藏近景栏。
完整保留 `observatory-review` 目录，用浏览器打开 `Observatory.html`。
左右键逐帧定位，M 键添加下潜验片标记，关闭前导出。切换对照后可拖动分界线或双击放大。

组装工具自动核对近景目录中的视频。带有时长的缩略图可直接播放短片。
点击“查看照片”可切换至同机位的原图。点击原图放大两倍，按 Esc 返回。
左右键切换机位。视频控件获得焦点时，方向键用于浏览器播放控制。

海天影片的首镜从片头播放。其余分镜跳到叠化结束后的第一帧。
关闭播放器后回到之前的下潜位置。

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

## 近岸整轮浪

用同一个播放器和同一份启用障碍物的潮汐岬工程采集两次。
使用 `reef` 和 `channels` 作为采集与编码命令的镜头标识。
两个机位以每秒 60 帧固定步进。每次从零开始，预热 36 帧后保留源帧 36 至 575。
整轮浪保留原速度，固定相机，无切换、叠化或淡出。

| 观察点 | 开始时间 | 帧号 | 观察内容 |
| --- | ---: | ---: | --- |
| 来浪 | 0 秒 | 0 | 中央石群和低处的沙面 |
| 触礁 | 3.95 秒 | 237 | 迎浪面水位抬升并产生白沫 |
| 绕石分流 | 4.75 秒 | 285 | 高石侧面、低石上方和石缝中的水流 |
| 退水 | 6.25 秒 | 375 | 水线回落和泡纹变薄 |
| 余沫消散 | 7.50 秒 | 450 | 中央石群周围的石缝与湿沙重新露出 |

制作近岸长片时，先编码四段运镜和 `reef`。
拼接直接复用五段视频流。第 1380 帧至 1919 帧为完整的低机位整轮浪。
以下命令分项调度。独立验片和点评页只要求两条固定机位原片。

```powershell
python -B tools/ocean_showcase.py --run "$run" --assemble-coast-cycle
python -B tests/ocean/check_reef_cycle.py "$run/showcase"
python -B tests/ocean/check_reef_cycle.py "$run/showcase" --cut "$run/showcase/coast-cycle.mp4"
python -B tools/ocean_review.py --run "$run" --cycles
```

提供 `--cut` 时从片头开始解码近岸长片。
程序逐像素核对第 1380 帧至末帧，要求与低机位原片完全相同。
可直接在含三部 MP4 的点评目录执行该检查。

在输出目录打开 `Reef-review.html`。暂停时切换机位保留当前帧。
播放时切换机位从同一时刻续播。时间码依次表示分、秒和帧。
如有同期的阻流对照、近岸长片或海天五镜，页面同时列出这些影片。
移动页面时保留影片与 `stills` 目录。

### 礁石阻流对照

保留 `reef` 的原始 PNG，使用相同的播放器、资源根和风化工程拍摄 `no-reef`。
采集工具只在新工程副本中关闭障碍物。
关卡中的波谱、岸线、光照、相机与网格保持一致。

```powershell
python -B tools/ocean_showcase.py --run "$run" --capture no-reef
python -B tools/ocean_review.py --run "$run" --compare-reef
python -B tools/ocean_review.py --run "$run" --cycles
```

对照片从两组源帧的 (480, 40) 开始，各取 960 × 1000 像素。
左侧关闭阻流，右侧开启阻流。画面上方 80 像素用于标注。
三条 9 秒影片可按帧切换。较长的运镜和海天五镜从片头开始播放。
复拍数据与水流方向见[礁石整轮浪实拍验收](../../docs/acceptance/ocean/2026-12-23-reef-film.md)。

### 可见白沫

[整轮浪验片](check_reef_cycle.py)使用像素坐标，原点在左上角，区间左闭右开。
低机位测区为 X 552 至 1380、Y 380 至 800。
俯视测区为 X 600 至 1460、Y 296 至 904。
更改相机、曝光或场景后需重新标定。

以 8 位 RGB 最小通道值至少 195、通道极差至多 24 统计亮白像素。
另以最小通道值至少 210、极差至多 18 统计亮白核心。
主测区亮白覆盖峰值至少占测区面积的 5%。
两种测量的峰值应在第 225 至 408 帧，且大于首半秒均值的 20 倍。

每半秒取 30 帧均值。第 6 至 8 秒的四段均值须依次下降。
最后一秒的两段均值均须低于对应峰值的 8%。
同步检查重复画面及固定沙面的亮度，排除定格与片尾黑场。
测区可能包含高光和下一道浪。余沫浓度与流量见[水动力验收](../../docs/acceptance/ocean/2026-12-23-reef.md)。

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
