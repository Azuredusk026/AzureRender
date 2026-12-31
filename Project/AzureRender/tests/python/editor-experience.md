# 编辑器交互验收

本记录适用于 Windows 安装版 Release 编辑器。回放使用独立项目副本和用户配置目录。输入来自编辑器的 ImGui 回放接口和发往测试窗口的 Windows 按键消息。实体键鼠手感和其他系统的文件关联未验证。

## 2026 年 12 月 31 日验收

Windows x64 安装版联验通过，四次编辑器会话均无 UI 错误。调度任务 `17796` 的回放编号为 `run-00eb8b7c`，共保留 11 张截图。可执行文件的 SHA-256 前 16 位为 `989c489e341d9cd5`。

`AzureEditor.Workspace`、多选属性、设置持久化与视图模式回归通过。三个阶段的模块边界违规均为 0。`editorIsolation` 的插件头文件包含和链接计数均为 0。

分项验证中曾出现冷启动超时和单次调度超时。延长启动等待后，在探索项目和独立检查项目中分别完成复测。原始日志保留在受管目录 `build/runs/20261231-143211-editor-experience-ae6c53`。

## 操作与结果

| 场景 | 验收依据 |
| --- | --- |
| 窗口与帮助 | 普通项目隐藏控件目录和 NPR 研究。开启开发者工具并重启后可打开控件目录。无模型服务时能进入配置。系统接受本地教程打开请求，快捷键总览可跳转偏好。 |
| 语言与设置 | 中英切换会保存个人偏好，重启后保留。项目设置有未保存标记，可恢复磁盘值。需重启的项目选项在当前会话保留原有效值。 |
| 操作反馈 | 保存后核对关卡内容。验证对象与资源标识复制、导入成功与失败、导出完成的通知。校验视口 PNG 并点击打开目录。 |
| 禁用与拾取 | 多选名称、C# 创建并附加、未保存时导出子树均有悬停说明。多选属性回归覆盖引用拾取的高亮、再次点击取消和 Esc 取消。 |
| 层级编辑 | F2 和右键均能原地改名。Esc 取消不增加历史。层级树复制后改名，切到视口再粘贴，副本保留复制时的名称。核对父子关系、组件、资源引用和单次撤销重做。 |
| 资源与命令 | 右键新建材质、关卡和预制体。读取材质，在新关卡放置预制体。Ctrl+K 支持中英文模糊搜索、执行命令、聚焦面板、定位对象和资源。 |

## 操作范围

复制和粘贴限于同一场景文档。选择保持不变时，副本与原对象同级。改选目标时，副本成为目标的子级。清空选择后粘贴到场景顶层。

子树保留局部变换，内部引用指向新对象。预制体实例复制为独立节点。外部引用目标缺失时，整次粘贴会被拒绝。

## 复验

在引擎根目录执行[交互回放](test_editor_experience.py)。下列命令中的 `$run` 指向受管验收目录，安装前缀为其下的 `installed`。共享构建和 GPU 任务通过调度队列执行。

```powershell
python -B tests/python/test_editor_experience.py --executable "$run/installed/bin/AzureRender.exe" --output "$run/experience" --open-tutorial
python -B tools/check_module_boundaries.py --source . --build-dir build/ninja-msvc-release --output "$run/boundaries-workflows-final.json"
```

`--open-tutorial` 会调用系统打开本地教程和截图目录。分项回放使用 `--only menus`、`--only feedback` 或 `--only workflows`。回放成功后写入 `experience/latest.json`。其 `root` 目录保留截图、输入记录和最终状态。
