#include "runtime/RuntimeServiceRegistry.hpp"
#include "runtime/RuntimeLifecycle.hpp"

#include <algorithm>

namespace azurerender {
RuntimeServiceRegistry::BindingChange::BindingChange(bool& flag) : active(flag) {
    if (active) throw std::logic_error("Recursive runtime service binding");
    active = true;
}

RuntimeServiceRegistry::Dispatch::Dispatch(RuntimeServiceRegistry& registry) : owner(registry) {
    if (owner.dispatching_ || owner.changing_) throw std::logic_error("Nested runtime dispatch");
    owner.dispatching_ = true;
}

void RuntimeServiceRegistry::install(std::type_index type, std::unique_ptr<IRuntimeService> next) {
    // Allocate the slot before attaching, then publish only a fully started service.
    if (slots_.size() == slots_.capacity())
        slots_.reserve(slots_.empty() ? 1 : slots_.size() * 2);
    try {
        next->onMount(runtime_);
        if (publishedRevision_ == runtime_.sceneRevision()) next->onSceneChanged(runtime_);
    } catch (...) {
        next->onUnmount(runtime_);
        throw;
    }
    slots_.push_back({type, std::move(next)});
}

bool RuntimeServiceRegistry::remove(std::type_index type) {
    if (dispatching_) throw std::logic_error("Cannot unmount a runtime service during dispatch");
    BindingChange change(changing_);
    const auto slot = std::find_if(slots_.begin(), slots_.end(), [type](const Slot& s) { return s.type == type; });
    if (slot == slots_.end()) return false;
    slot->service->onUnmount(runtime_);
    slots_.erase(slot);
    return true;
}

RuntimeServiceRegistry::~RuntimeServiceRegistry() {
    changing_ = true;
    while (!slots_.empty()) {
        slots_.back().service->onUnmount(runtime_);
        slots_.pop_back();
    }
}

void RuntimeServiceRegistry::sceneChanged() {
    publishedRevision_ = runtime_.sceneRevision();
    try {
        visit([&](auto& service) { service.onSceneChanged(runtime_); });
    } catch (...) {
        publishedRevision_.reset();
        throw;
    }
}
void RuntimeServiceRegistry::stepBegin(double dt) {
    visit([&](auto& service) { service.onStepBegin(runtime_, dt); });
}
void RuntimeServiceRegistry::systemsBegin() {
    visit([&](auto& service) { service.onSystemsBegin(runtime_); });
}
void RuntimeServiceRegistry::stepEnd(double dt) {
    visit([&](auto& service) { service.onStepEnd(runtime_, dt); });
}
} // namespace azurerender
