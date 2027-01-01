# 音频混音器

在工程的 `.azureproject` 文件中，将 `"audio-mixer"` 加入 `plugins` 数组。
重新打开工程，选择 **Window > Audio > Audio Mixer**。
点击工具栏右端的 **••• > Expand** 展开混音台。选择 **••• > Dock** 返回停靠面板。
已有 CMake 缓存时，将 `AzureAudioMixerEditor` 加入 `AZURE_EDITOR_PLUGINS` 并重新配置。

## 面板布局

顶部绑定条显示预设路径和未保存标记。**Ping** 在 Project 中定位预设。**Save** 保存当前预设。
下方单行工具栏提供播放、停止、单步和监听。
可用宽度较小时，工具栏将放不下的操作移入 **•••**。
此菜单也提供预设管理、**Undo**、**Redo**、**Clear** 和 **Reset All**。

停靠面板提供七条总线的增益和电平表。展开后，各通道条显示推子、静音和独奏。
下方属性表左列显示 **Gain**、**Pitch**、**Low Pass** 和 **High Pass**，右列编辑对应数值。
声部区的 **Bus** 和 **Clip** 用于选择路由与音频片段。
宽度不足时，**Sources…** 收纳 **Add Selected** 和 **Apply to Selected…**。

## 场景中的 Audio Source

没有已路由的有效音源时，声部区显示接入说明。选择一条分组总线和一个 AudioClip。

- 单选物体后点击 **Add Audio Source** 添加音源。没有单选物体时，**Create Audio Source** 新建物体。音源默认关闭自动播放，添加音源和写入分组参数可一并撤销。
- 已有音源可先分配音频或启用音源，再点 **Apply to Selected…** 确认路由。保存场景后，播放器读取物体上的 `azure.audio-source` 与 `azure.audio-mix`。预设参数按应用时的值写入，后续调整总线时可再次应用。
- **Create Test Voice** 将所选音频送入试听声部，场景保持原状。没有可用音频时，先在 Project 中导入音频文件。

## 试听流程

1. 单击 Music、Ambience、Voice、Sound Effects、Interface 或 Foley 选择分组。
   从工程音频清单选择资产并点击 **Add Clip**，或在层级中选中音源，点击 **Add Selected**。
   同一资产可进入多个分组。一个场景文档最多同时预览 24 个声部。
2. 点击 **Play**。默认使用无声的 48 kHz 双声道软件回环。
   **Pause** 保留游标和最后一帧读数。**Step** 推进 800 帧。
   **Stop** 复位读数和游标。**••• > Clear** 同时释放音频句柄。
3. 拖动推子，或按住 Ctrl 单击下方的数值框。增益范围为 0 至 1。
   Master 和分组的音高倍率相乘，结果限制在 0.25 至 4。
   高低通取值为 0 至 20,000 Hz。0 表示旁路。
   两级同时生效时，低通取较低频率，高通取较高频率。
4. 在通道条上右键选择 **Reset Bus**、**Mute** 或 **Solo**。**Reset Bus** 只重置目标总线，**••• > Reset All** 重置全部总线。
   Mute 将增益置零，游标继续推进。Solo 每次选中一个分组并解除该组静音。
   对独奏组静音或点击 Master 的 **End Solo** 可结束独奏。Master 的静音优先于独奏。
5. 如需听到声音，点击 **Monitor** 并确认当前默认输出设备适合试听。
   设备支路额外乘以 `0.08 / 已载入声部数`。面板读数取自软件回环。
   设备不可用时保留无声回环。关闭设备试听可随时返回回环。

设备支路从当前解码游标启动，使用设备时钟。
解码预读和设备缓冲可能造成时间差。它用于短时试听，不测量系统输出延迟。
独立计时线程在五秒后暂停设备，主线程在后续帧回收句柄。
暂停、切换面板或文档、进入 Play 和卸载插件时也结束设备试听。
插件保留系统音量和静音设置。

## 电平和场景

每个有声部的分组由独立的原生 `AudioRuntime` 混音。
分组输出含音源音量、分组增益和 Master 增益。
Master 逐样本汇总各分组，保留相位抵消和超出满幅的读数。

- Peak 取当前窗口所有声道的最大绝对值。细线按每秒 20 dB 回落。
- RMS 取所有声道样本的平方平均值再开方。两列都以 dBFS 显示。
- 声部包络来自原生滤波器之后、增益之前。改变滤波参数时，首个窗口可包含预读样本。
  详见[运行时音频](../../../docs/runtime/compressed-audio.md)。

从场景添加音源时，回环采用其资产、音源音量、起点和循环设置。
预览使用面板中的混音参数，场景保持原状。
选择分组并点击 **Apply to Selected…**，确认后统一写入 `azure.audio-mix`。
该操作替换所选节点的混音参数，开启包络计量并保留音源配置。
独奏只作用于试听。批量应用可整体撤销。保存场景后，Player 直接使用原生组件。

编辑器 Play 期间，面板只读显示 `PresentationRuntime` 的场景声部。
可观察实际播放、解码游标、配置增益和已启用的包络。
分组 Peak 和 RMS 由编辑态回环提供。停止 Play 后可手动继续回环。

## 工程预设

在 **Assets > Create > Audio Mixer Preset** 创建默认预设。
双击 `.azuremix` 或通过 **••• > Choose Preset…** 搜索并选择已有预设。
未载入预设时，**••• > Load** 优先打开 `assets:/Mix.azuremix`。
缺少此文件时，菜单提示将打开的第一个预设。

**••• > Create Preset** 将当前混音保存到新文件，首选 `assets:/Mix.azuremix`。重名时自动追加序号。
重新打开当前资产会保留未保存的修改。
切换预设前先保存修改，或用 **••• > Reload** 恢复磁盘版本。

**Save** 把七条总线的参数、静音和独奏写入版本 1 的 JSON。
文件不含声部路径、播放游标或设备权限。其他场景可直接加载。
打开现有文件后可以原位保存。文件在外部变化时，请重新加载或另存。
连续拖动合并为一次编辑。修改参数、重置和加载预设均可撤销。
撤销和重做恢复预设绑定与参数。未保存标记按对应文件最近一次成功加载或保存的内容计算。
回到保存时的参数后，未保存标记消失。保存前仍会检查磁盘文件是否有外部修改。

预设是独立资产，绑定条显示 **Unbound**。场景音源保存应用时的参数副本。
Music、Ambience、Sound Effects 和 Interface 的序列化标识分别为 `BGM`、`Ambient`、`SFX` 和 `UI`。
Master、Voice 和 Foley 使用同名标识。

面板与自动入口共用 `EditRegistry`。通过 `mixer.describe` 或 `audioMixer` 观察状态。
`mixer.add`、`mixer.remove`、`mixer.transport` 和 `mixer.listen` 控制试听。
`mixer.control` 和 `mixer.reset` 管理总线。重置时可传 `bus` 指定单条总线。
`mixer.create` 使用 `destination`，`mixer.load` 使用 `asset` 标识或 `path` 路径，`mixer.save` 可传 `copy` 另存。
`mixer.add-source` 和 `mixer.apply` 分别用于添加带路由的音源和更新所选音源。

[原生夹具](../../../tests/audio_mixer/AudioMixerTests.cpp)与[窗口回放](../../../tests/plugins/audio_window.py)
只生成临时的正弦和脉冲信号。[验收记录](../../../tests/plugins/README.md)列出实测范围。
