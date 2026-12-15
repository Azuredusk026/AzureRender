#include "rhi/OneShotSubmission.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
using namespace azurerender::rhi;
constexpr auto oom = VK_ERROR_OUT_OF_HOST_MEMORY;
constexpr auto lost = VK_ERROR_DEVICE_LOST;

void require(bool condition) {
    if (!condition) throw std::runtime_error("One-shot invariant violated");
}

struct Ops {
    VkResult allocation = VK_SUCCESS;
    VkResult start = VK_SUCCESS;
    VkResult finish = VK_SUCCESS;
    VkResult submission = VK_SUCCESS;
    VkResult queue = VK_SUCCESS;
    VkResult device = VK_SUCCESS;
    int allocations = 0, releases = 0, submissions = 0, queueWaits = 0, deviceWaits = 0;
    int ownersReleased = 0, reports = 0;
    bool outOfOrder = false;

    VkResult allocate(VkCommandBuffer& cmd) {
        ++allocations;
        cmd = reinterpret_cast<VkCommandBuffer>(this);
        return allocation;
    }
    VkResult begin(VkCommandBuffer) const { return start; }
    VkResult end(VkCommandBuffer) const { return finish; }
    VkResult submit(VkCommandBuffer) { ++submissions; return submission; }
    VkResult wait() { ++queueWaits; return queue; }
    VkResult waitDevice() { ++deviceWaits; return device; }
    void free(VkCommandBuffer cmd) noexcept {
        outOfOrder |= reinterpret_cast<Ops*>(cmd) != this;
        ++releases;
    }
    void report(VkResult, VkResult) { ++reports; }
    [[noreturn]] void fatal(const char* label, VkResult first, VkResult last) {
        std::fprintf(stderr, "%s waits=%d,%d submits=%d queue=%d device=%d frees=%d owners=%d\n",
                     label, int(first), int(last), submissions, queueWaits, deviceWaits, releases,
                     ownersReleased);
        std::fflush(stderr);
        std::_Exit(86);
    }
    std::shared_ptr<void> owner() {
        return std::shared_ptr<void>(this, [](Ops* self) {
            self->outOfOrder |= self->releases != self->ownersReleased + 1;
            ++self->ownersReleased;
        });
    }
};

void record(VkCommandBuffer cmd) { require(cmd != VK_NULL_HANDLE); }

template<class F>
void expect(F run, OneShotStage stage, VkResult failure, VkResult idle, bool pending) {
    try {
        run();
    } catch (const OneShotError& error) {
        require(error.stage == stage && error.result == failure && error.idle == idle);
        require(error.pending == pending);
        return;
    }
    throw std::runtime_error("Missing one-shot failure");
}

void earlyFailures() {
    for (auto stage : {OneShotStage::Allocate, OneShotStage::Begin, OneShotStage::End,
                       OneShotStage::Submit}) {
        for (auto failure : {oom, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_UNKNOWN}) {
            Ops ops;
            OneShotSubmission work;
            if (stage == OneShotStage::Allocate) ops.allocation = failure;
            if (stage == OneShotStage::Begin) ops.start = failure;
            if (stage == OneShotStage::End) ops.finish = failure;
            if (stage == OneShotStage::Submit) ops.submission = failure;
            expect([&] { work.run(ops, "early", ops.owner(), record); },
                   stage, failure, VK_NOT_READY, false);
            require(ops.releases == (stage == OneShotStage::Allocate ? 0 : 1));
            require(ops.submissions == (stage == OneShotStage::Submit ? 1 : 0));
            require(!work.pending() && ops.ownersReleased == 1 && !ops.queueWaits && !ops.deviceWaits);
        }
    }
    struct Cancel {};
    bool cancelled = false;
    Ops ops;
    OneShotSubmission work;
    try {
        work.run(ops, "cancel", ops.owner(), [](VkCommandBuffer cmd) { if (cmd) throw Cancel{}; });
    } catch (const Cancel&) { cancelled = true; }
    require(cancelled);
    require(ops.releases == 1 && ops.ownersReleased == 1 && !ops.outOfOrder && !ops.submissions);
    work.run(ops, "retry", ops.owner(), record);
    require(ops.releases == 2 && ops.ownersReleased == 2 && !ops.outOfOrder);
    require(ops.submissions == 1 && ops.queueWaits == 1 && !ops.deviceWaits);
}

void retain(Ops& ops, OneShotSubmission& work) {
    ops.queue = oom;
    expect([&] { work.run(ops, "batch", ops.owner(), record); },
           OneShotStage::Wait, oom, oom, true);
    require(work.pending() && !ops.releases && !ops.ownersReleased);
    require(ops.queueWaits == 1 && !ops.deviceWaits);
}

void deferred() {
    Ops ops;
    OneShotSubmission work;
    retain(ops, work);
    expect([&] { work.run(ops, "blocked", {}, record); },
           OneShotStage::Retire, oom, oom, true);
    require(ops.queueWaits == 2 && ops.allocations == 1 && !ops.releases && !ops.ownersReleased);
    require(!work.retire(ops, VK_NOT_READY));
    require(!ops.releases && !ops.ownersReleased);
    ops.queue = VK_SUCCESS;
    work.run(ops, "retry", ops.owner(), record);
    require(ops.queueWaits == 4 && ops.submissions == 2 && !ops.deviceWaits);
    require(ops.releases == 2 && ops.ownersReleased == 2 && !ops.outOfOrder);
    require(!work.pending());
    work.beforePoolDestroy(ops, VK_SUCCESS);
    require(ops.releases == 2 && ops.ownersReleased == 2);
}

void shutdown() {
    for (auto device : {VK_SUCCESS, lost, oom}) {
        for (auto queue : {VK_SUCCESS, lost}) {
            Ops ops;
            OneShotSubmission work;
            retain(ops, work);
            ops.queue = queue;
            work.beforePoolDestroy(ops, device);
            work.beforePoolDestroy(ops, device);
            require(!work.pending() && ops.queueWaits == (device == oom ? 2 : 1));
            require(work.deviceLost() == (device == lost || (device == oom && queue == lost)));
            require(ops.releases == 1 && ops.ownersReleased == 1 && !ops.outOfOrder);
            require(ops.reports == (device == VK_SUCCESS ? 0 : 1));
        }
    }
}

void recovery() {
    for (auto completion : {VK_SUCCESS, lost}) {
        Ops ops;
        OneShotSubmission work;
        ops.queue = oom;
        ops.device = completion;
        expect([&] { work.run(ops, "borrow", {}, record); },
               OneShotStage::Wait, oom, completion, false);
        require(ops.releases == 1 && ops.queueWaits == 1 && ops.deviceWaits == 1);
        require(!work.pending() && work.deviceLost() == (completion == lost));
    }
    for (bool submitLost : {false, true}) {
        Ops ops;
        OneShotSubmission work;
        if (submitLost) ops.submission = lost;
        ops.queue = lost;
        expect([&] { work.run(ops, "device", ops.owner(), record); },
               submitLost ? OneShotStage::Submit : OneShotStage::Wait, lost, lost, false);
        require(!work.pending() && work.deviceLost() && ops.releases == 1);
        require(ops.ownersReleased == 1 && !ops.outOfOrder && ops.queueWaits == 1);
        expect([&] { work.run(ops, "stop", {}, record); },
               OneShotStage::Retire, lost, lost, false);
        require(ops.allocations == 1 && ops.submissions == 1);
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 2) {
        Ops ops;
        OneShotSubmission work;
        ops.queue = oom;
        ops.device = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        if (std::strcmp(argv[1], "borrow") == 0)
            work.run(ops, "borrow", {}, record);
        if (std::strcmp(argv[1], "shutdown") == 0) {
            retain(ops, work);
            work.beforePoolDestroy(ops, ops.waitDevice());
        }
        return 1;
    }
    earlyFailures();
    deferred();
    shutdown();
    recovery();
    std::puts("PASS early=12 cancel=1 retry=1 retained=1 shutdown=6 recovery=2 lost=2");
}
