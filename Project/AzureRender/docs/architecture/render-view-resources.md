# 渲染视图资源

每个视图在组装渲染图时持有一个 `RenderGraphBlackboard`。功能以 `RenderGraphKey<T>` 发布和查找本次组装所需的值。主视图与捕获视图可以用同名键发布各自的资源句柄。句柄指向的资源由图或外部资源所有者管理。

`publish` 对空名称和重复发布抛出 `std::invalid_argument`。`find` 在键缺失时返回空指针，在名称匹配而类型不符时抛出 `std::logic_error`。返回的指针随黑板内的值存活。

Release 用例 `AzureRender.RenderGraphBlackboard` 覆盖双视图隔离、缺项、类型冲突和重复发布。接口及夹具来源为 `cef6ea1`。
