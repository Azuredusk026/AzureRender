#pragma once

#include <vulkan/vulkan.h>

#include <cstdio>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace azurerender::rhi {

enum class OneShotStage { Allocate, Begin, End, Submit, Wait, Retire };

class OneShotError final : public std::runtime_error {
public:
    OneShotError(const char* label, OneShotStage operation, VkResult failure,
                 VkResult completion, bool retained)
        : std::runtime_error(std::string(label) + " failed at " + stageName(operation)
              + " with VkResult " + std::to_string(failure)
              + ", completion " + std::to_string(completion)),
          stage(operation), result(failure), idle(completion), pending(retained) {}

    const OneShotStage stage;
    const VkResult result;
    const VkResult idle;
    const bool pending;

private:
    static const char* stageName(OneShotStage stage) noexcept {
        switch (stage) {
        case OneShotStage::Allocate: return "allocate";
        case OneShotStage::Begin: return "begin";
        case OneShotStage::End: return "end";
        case OneShotStage::Submit: return "submit";
        case OneShotStage::Wait: return "wait";
        case OneShotStage::Retire: return "retire";
        }
        return "unknown";
    }
};

// Access is externally serialized with the command pool and device queues.
// One pending batch blocks all subsequent submissions until it retires.
class OneShotSubmission {
public:
    OneShotSubmission() = default;
    OneShotSubmission(const OneShotSubmission&) = delete;
    OneShotSubmission& operator=(const OneShotSubmission&) = delete;

    ~OneShotSubmission() {
        if (pending()) {
            std::fputs("Unretired Vulkan one-shot at backend destruction\n", stderr);
            std::terminate();
        }
    }

    bool pending() const noexcept { return command_ != VK_NULL_HANDLE; }
    bool deviceLost() const noexcept { return lost_; }

    // Only a wait on this device or this queue proves completion. A device
    // loss from submit itself does not certify that the command can be freed.
    template<class Ops>
    bool retire(Ops& ops, VkResult idle) noexcept {
        if (!pending()) return true;
        if (idle != VK_SUCCESS && idle != VK_ERROR_DEVICE_LOST) return false;
        lost_ |= idle == VK_ERROR_DEVICE_LOST;
        ops.free(std::exchange(command_, VK_NULL_HANDLE));
        owner_.reset();
        return true;
    }

    template<class Ops>
    void beforePoolDestroy(Ops& ops, VkResult deviceIdle) {
        if (!pending()) return;
        VkResult idle = deviceIdle;
        if (!retire(ops, idle)) {
            idle = ops.wait();
            if (!retire(ops, idle)) ops.fatal("shutdown", deviceIdle, idle);
        }
        if (deviceIdle != VK_SUCCESS || idle != VK_SUCCESS)
            ops.report(deviceIdle, idle);
    }

    template<class Ops, class Record>
    void run(Ops& ops, const char* label, std::shared_ptr<void> owner, const Record& record) {
        if (active_) throw std::logic_error("Nested one-shot submission");
        active_ = true;
        struct Reset {
            bool& active;
            ~Reset() { active = false; }
        } reset{active_};

        if (pending()) {
            const auto idle = ops.wait();
            retire(ops, idle);
            if (idle != VK_SUCCESS)
                throw OneShotError(label, OneShotStage::Retire, idle, idle, pending());
        }
        if (lost_)
            throw OneShotError(label, OneShotStage::Retire, VK_ERROR_DEVICE_LOST,
                               VK_ERROR_DEVICE_LOST, false);

        VkCommandBuffer cmd = VK_NULL_HANDLE;
        const auto check = [&](OneShotStage stage, VkResult result) {
            if (result == VK_SUCCESS) return;
            lost_ |= result == VK_ERROR_DEVICE_LOST;
            throw OneShotError(label, stage, result, VK_NOT_READY, false);
        };
        check(OneShotStage::Allocate, ops.allocate(cmd));
        VkResult submit;
        try {
            check(OneShotStage::Begin, ops.begin(cmd));
            record(cmd);
            check(OneShotStage::End, ops.end(cmd));
            submit = ops.submit(cmd);
            // A rejected submission that cannot leave resources unchanged must report device loss.
            if (submit != VK_SUCCESS && submit != VK_ERROR_DEVICE_LOST)
                check(OneShotStage::Submit, submit);
        } catch (...) {
            ops.free(cmd);
            throw;
        }

        // No allocation or throwing operation between submission and takeover.
        command_ = cmd;
        owner_ = std::move(owner);
        lost_ |= submit == VK_ERROR_DEVICE_LOST;
        const auto first = ops.wait();
        auto idle = first;
        if (!retire(ops, first) && !owner_) {
            // Borrowed operands may be stack-owned. Never unwind them while
            // a submitted command could still refer to them.
            idle = ops.waitDevice();
            if (!retire(ops, idle)) ops.fatal(label, first, idle);
        }
        if (submit != VK_SUCCESS)
            throw OneShotError(label, OneShotStage::Submit, submit, idle, pending());
        if (first != VK_SUCCESS)
            throw OneShotError(label, OneShotStage::Wait, first, idle, pending());
    }

private:
    VkCommandBuffer command_ = VK_NULL_HANDLE;
    std::shared_ptr<void> owner_;
    bool active_ = false;
    bool lost_ = false;
};

} // namespace azurerender::rhi
