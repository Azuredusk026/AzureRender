# 工具夹具

本目录保存由生成命令、实验工具和回归用例复用的数据与计算。
工具作者维护输入格式、资源定位和公共计算。各用例负责启动宿主、选择场景并判断结果。

| 场景 | 模块 |
| --- | --- |
| 分层动画与铰链 | [铰链模型](hinge.py)、[动作绑定](bound_animation.py)、[绑定配置](vent-action-bindings.json) |
| 高度雾和颜色 | [雾传输](height_fog.py)、[颜色解码](color.py) |
| 探针 | [角色表面](character_probe.py)、[立方体采样](cube_probe.py) |
| 投影发丝 | [投影与材质](projected_hair.py)、[积分输入](hair_integral.py) |
| 反射 | [相机](reflection_camera.py)、[控制量](reflection_controls.py) |

项目组件封装、JSON 读写和文件摘要由[项目数据模块](../project_data.py)提供。
编辑器和 Player 共用[端点通信](../validation_endpoint.py)。
[Player 会话](player_session.py)从项目描述读取启动关卡，允许回放指定目标关卡。
会话通过界面输入和查询检查状态，关闭窗口后核对资源释放。
编辑器回放通过[脚本快照](../narrative_playback.py)读取字段。
[角色夹具](../character_test_fixture.py)提供庭院资源和回放帧数。
[维护夹具](maintenance.py)在 `build/maintenance/tests` 隔离临时目录与 Git 元数据。

从引擎根目录执行 `python -B tests/python/test_tool_fixtures.py`。
该检查在独立目录准备动画工程，并核对字节误差、脚本字段和通信封装。
运行环境需要 NumPy 和 Pillow。
