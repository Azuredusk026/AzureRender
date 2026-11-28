# 渲染视图资源

每个视图在组装渲染图时持有一个 `RenderGraphBlackboard`。功能以 `RenderGraphKey<T>` 发布和查找本次组装所需的值。主视图与捕获视图可以用同名键发布各自的资源句柄。句柄指向的资源由图或外部资源所有者管理。

`publish` 对空名称和重复发布抛出 `std::invalid_argument`。`find` 在键缺失时返回空指针，在名称匹配而类型不符时抛出 `std::logic_error`。返回的指针随黑板内的值存活。

Release 用例 `AzureRender.RenderGraphBlackboard` 覆盖双视图隔离、缺项、类型冲突和重复发布。接口及夹具来源为 `cef6ea1`。

## 虚拟资源与设备执行

功能在声明通道时调用 `createTransientImage` 或 `createTransientBuffer`，用 `markOutput` 声明输出，用 `markSideEffect` 保留外部副作用。没有显式执行根的图执行全部通道。编译后的图通过 `realizeResources` 向资源池取得本次提交的租约。提交围栏完成后，池的所有者调用 `retireFrame`。外部历史资源由视图持有，并在下一帧导入最终状态。

`AzureGraph` 编译渲染图和瞬态池，`AzureRhi` 编译设备后端。两个目标的对象均进入 `AzureRenderCore` 静态库。设备以 `supportsImage` 查询形状、格式和用途支持。来源为 `4a5a356` 和 `cf234e8`。Release 夹具在 RTX 4060 Laptop GPU 完成三维、数组和普通二维图像的提交与释放。
