# Android 头盔资格检查与采集

[移动端工具](../tools/mobile.py)面向 Android API 35 及以上的 ARM64 设备。
设备需要开启 USB 调试并授权当前电脑。
命令通过 `adb -s` 选择序列号，目标应只有一块 Mali GPU。
2026 年 12 月 19 日构建时，ADB 设备列表为空。
Pixel 7 头盔组等待真机验证，[球体基线](../evidence/2026-12-19-pixel7/README.md)单独保存。

## 构建与短测

在 `experiments/thesis` 下用 PowerShell 7.4 以上版本运行。
`$run` 是新的受管任务绝对路径，`$serial` 是授权设备序列号。
将 SDK 的 platform-tools 加入 PATH，并按[公开场景说明](scenes.md)准备头盔。
[构建脚本](../tools/build_android.ps1)使用 Windows 版 NDK 和 Vulkan SDK。

```powershell
adb devices -l
$b = "$run/android"
./tools/build_android.ps1 -Ndk $env:ANDROID_NDK_ROOT -VulkanSdk $env:VULKAN_SDK -OutputDir $b
New-Item -ItemType Directory "$b/scenes"
Copy-Item "$run/build/scenes/helmet.scene","$run/build/scenes/helmet.json" "$b/scenes/"
python -B tools/mobile.py $serial $b "$run/phone-smoke"
```

每次部署使用独立的 `/data/local/tmp/azr-thesis-*` 目录。
工具上传两份程序、九份 SPIR-V 和头盔场景，逐项核对 SHA-256。
结束时仅移除本次部署文件及空目录。设备中断后应检查临时目录。

资格查询覆盖图形队列、时间戳、附件用途及 sRGB 纹理数组。
程序尝试创建支持 DRLR 的设备。
独立写入掩码与线性采样能力由实际渲染程序复查。
短测固定在 C 组第零帧，分辨率为 1920 × 1080。

三条路径各启一次进程，预热 30 帧，测量 60 帧。
工具检查调用、设备、帧数、输出尺寸和图像摘要。
`raw/` 保存运行记录，`smoke.json` 保存资格、环境、摘要和失败原因。
状态 `visual-only` 仅表示短测通过。

## 正式采集

每步通过后接续下步。预实验和冻结计划分别使用新目录。
中断续跑使用原正式目录和一致的设备与构建。

```powershell
python -B tools/study.py pilot "$run/phone-pilot" --build $b --serial $serial
python -B tools/study.py freeze "$run/phone-study" --pilot "$run/phone-pilot"
python -B tools/study.py collect "$run/phone-study" --build $b --serial $serial
python -B tools/study.py audit "$run/phone-study"
```

温度来自 `dumpsys battery`，转换为摄氏度。热状态来自 `dumpsys thermalservice`。
频率读取 GPU devfreq 的 `cur_freq`，从 Hz 转为 MHz。
读取失败时保存空值和原因。各传感器仅代表进程边界的状态。

[离线测试](../tests/test_mobile.py)使用模拟设备响应验证错误分支。
执行 `python -B -m unittest discover -s tests -p test_mobile.py -v` 可核对拒绝记录。
