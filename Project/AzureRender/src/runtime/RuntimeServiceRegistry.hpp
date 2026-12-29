#pragma once

#include "runtime/IRuntimeService.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <typeindex>
#include <type_traits>
#include <utility>
#include <vector>

namespace azurerender {
class GameRuntime;

// One small, ordered set per game. Empty sessions allocate no service slots.
// Returned references remain valid until the corresponding service is unmounted.
class RuntimeServiceRegistry final {
public:
    explicit RuntimeServiceRegistry(RuntimeLifecycle& runtime) : runtime_(runtime) {}
    ~RuntimeServiceRegistry();
    RuntimeServiceRegistry(const RuntimeServiceRegistry&) = delete;
    RuntimeServiceRegistry& operator=(const RuntimeServiceRegistry&) = delete;

    template<class T> const T* find() const noexcept {
        static_assert(std::is_base_of_v<IRuntimeService, T> && !std::is_const_v<T> && !std::is_volatile_v<T>);
        for (const auto& slot : slots_)
            if (slot.type == typeid(T)) return static_cast<const T*>(slot.service.get());
        return nullptr;
    }
    template<class T> T* find() noexcept {
        return const_cast<T*>(std::as_const(*this).find<T>());
    }
    template<class T> const T& get() const {
        if (auto* service = find<T>()) return *service;
        throw std::logic_error("Runtime service is not mounted");
    }
    template<class T> T& get() { return const_cast<T&>(std::as_const(*this).get<T>()); }
    template<class T, class... Args> T& mount(Args&&... args) {
        BindingChange change(changing_);
        if (find<T>()) throw std::logic_error("Duplicate runtime service");
        auto next = std::make_unique<T>(std::forward<Args>(args)...);
        auto& instance = *next;
        install(typeid(T), std::move(next));
        return instance;
    }
    template<class T> T& ensure() {
        if (auto* current = find<T>()) return *current;
        return mount<T>();
    }
    template<class T> bool unmount() {
        static_assert(std::is_base_of_v<IRuntimeService, T>);
        return remove(typeid(T));
    }
    [[nodiscard]] std::size_t size() const noexcept { return slots_.size(); }

private:
    friend class GameRuntime;
    struct Slot {
        std::type_index type;
        std::unique_ptr<IRuntimeService> service;
    };
    struct BindingChange {
        explicit BindingChange(bool& flag);
        ~BindingChange() { active = false; }
        BindingChange(const BindingChange&) = delete;
        bool& active;
    };
    struct Dispatch {
        explicit Dispatch(RuntimeServiceRegistry& owner);
        ~Dispatch() { owner.dispatching_ = false; }
        Dispatch(const Dispatch&) = delete;
        RuntimeServiceRegistry& owner;
    };
    void install(std::type_index type, std::unique_ptr<IRuntimeService> next);
    bool remove(std::type_index type);
    void sceneChanged();
    void stepBegin(double dt);
    void systemsBegin();
    void stepEnd(double dt);

    // A callback may request another service. The next phase sees the new
    // slot. The service object itself stays stable if the vector grows.
    template<class Callback> void visit(Callback callback) {
        const auto count = slots_.size();
        for (std::size_t i = 0; i < count; ++i) callback(*slots_[i].service);
    }

    RuntimeLifecycle& runtime_;
    std::vector<Slot> slots_;
    std::optional<std::uint64_t> publishedRevision_;
    bool changing_ = false;
    bool dispatching_ = false;
};
} // namespace azurerender
