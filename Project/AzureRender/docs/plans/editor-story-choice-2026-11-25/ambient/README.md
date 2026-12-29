# 剧情环境声制作验收

## 替换回顾场景的环境声

打开小剧场的回顾场景，在 `observer` 对象的音源组件中选择替换资源。
保留循环、自动播放和音量设置，保存并重开项目。
玩家从菜单按 1 进入回顾，按 R 离开，再按 1 返回。

两个独立的 AAC 资源使用 G23 的 CC0 测试音生成。
每个资源均超过三十秒，Player 使用流式读取器播放。
回放在每次切换后读取场景版本和音频启动数，再尝试独占读取两个文件。
Windows 返回共享冲突表示文件正被占用，独占读取成功表示文件已释放。
同一进程的四次观察对应菜单、回顾、菜单和回顾。

## 复验入口

在引擎目录执行以下命令。`$install` 指向候选安装目录，
`$tone` 指向 G23 音频夹具的 `reference.aac`，`$output` 为受管任务内的新目录。

```powershell
python -B tests/python/test_editor_story_ambient.py --install $install --tone $tone --output $output
```

## 替换结果

批次 `2574` 使用安装批次 `2530` 的编辑器与 Player。
基线两次进入回顾均打开原音源。替换后两次进入均打开新音源，原文件始终可独占读取。
每次离开回顾后，两份文件都可独占读取。两轮的播放启动数均依次为 0、1、1、2。
运行时场景版本依次为 2 至 5，退出报告中的关卡会话版本为 4。
[绑定与观察值](replacement.json) · [操作、运行日志和复验音频](replacement.zip)

## 音源搬移与绑定恢复

在项目副本中，用内容浏览器的移动操作将替换音源移到 `assets:/环境声/回顾.aac`。
预览受影响的文件后应用移动，依次执行内容撤销和重做，再重开回顾场景。

批次 `2578` 核对了五个时点的资产标识、资源摘要和音源组件。
移动、撤销、重做和重开均保留了同一绑定，音频文件与其元数据一同搬移。
Player 两次从中文路径打开音源，离场后释放文件，两次进场共启动两次播放。
[搬移收据](relocation.json) · [内容操作与玩家日志](relocation.zip)

复验时，`$project` 指向替换回放生成的小剧场项目描述文件，`$moveOutput` 为新目录。

```powershell
python -B tests/python/test_editor_story_ambient_move.py --install $install --project $project --output $moveOutput
```
