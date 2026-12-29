#pragma once

namespace azurerender {
class RuntimeLifecycle;

// Session services live on the simulation thread. The owning runtime controls
// scene publication and steps. Services own only their own domain state.
class IRuntimeService {
public:
    virtual ~IRuntimeService() = default;
    virtual void onMount(RuntimeLifecycle&) {}
    virtual void onSceneChanged(RuntimeLifecycle&) {}
    virtual void onStepBegin(RuntimeLifecycle&, double) {}
    virtual void onSystemsBegin(RuntimeLifecycle&) {}
    virtual void onStepEnd(RuntimeLifecycle&, double) {}
    virtual void onUnmount(RuntimeLifecycle&) noexcept {}
};
} // namespace azurerender
