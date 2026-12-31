#include "app/GpuTimingHistory.hpp"
#include "render/ViewTimestamps.hpp"

#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace {
using namespace azurerender;
using Path = RenderSettings::RenderPath;
template<class T> T handle(std::uintptr_t i) {
    if constexpr (std::is_pointer_v<T>) return reinterpret_cast<T>(i);
    else return static_cast<T>(i);
}

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Probe {
    unsigned created = 0, destroyed = 0, reads = 0;
    bool failSecond = true, partial = false, fullRange = false;
} probe;

VKAPI_ATTR VkResult VKAPI_CALL createPool(VkDevice, const VkQueryPoolCreateInfo* info,
                                           const VkAllocationCallbacks*, VkQueryPool* result) {
    if (info->queryType != VK_QUERY_TYPE_TIMESTAMP ||
        info->queryCount != (probe.fullRange ? 4 : 4 + 2 * ViewTimestamps::maxPasses))
        return VK_ERROR_INITIALIZATION_FAILED;
    if (probe.failSecond && probe.created == 1) {
        *result = handle<VkQueryPool>(99);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    *result = handle<VkQueryPool>(++probe.created);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL destroyPool(VkDevice, VkQueryPool, const VkAllocationCallbacks*) {
    ++probe.destroyed;
}

VKAPI_ATTR VkResult VKAPI_CALL readPool(VkDevice, VkQueryPool, std::uint32_t first, std::uint32_t count,
                                         std::size_t bytes, void* output, VkDeviceSize stride, VkQueryResultFlags flags) {
    if (stride != 16 || bytes != count * stride || count != 4 || (first != 0 && first != 4) ||
        flags != (VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT))
        return VK_ERROR_INITIALIZATION_FAILED;
    ++probe.reads;
    std::uint64_t values[] = {254, 1, 255, 1, 2, 1, 6, 1};
    if (first) values[7] = 0;
    if (!first && probe.partial) values[3] = 0;
    if (probe.fullRange) values[0] = ~std::uint64_t{1};
    std::memcpy(output, values, bytes);
    return first || probe.partial ? VK_NOT_READY : VK_SUCCESS;
}

void run() {
    const auto device = handle<VkDevice>(1);
    ViewTimestamps queries(2, {createPool, destroyPool, readPool});
    queries.open(device, 0, 0, false);
    check(!queries.prepare(1, true).pool, "Unsupported timestamps must not allocate a pool");
    queries.submitted(1, {1, Path::Traditional, 0, true});
    const auto unsupported = queries.retire(1);
    check(unsupported && unsupported->frameMs < 0 && !probe.reads, "Unexpected inspector timing");
    bool failed = false;
    try { queries.open(device, 8, 1.e6, true); } catch (const std::runtime_error&) { failed = true; }
    check(failed && probe.created == probe.destroyed, "Partial creation must release only owned pools");
    probe.failSecond = false;
    queries.open(device, 8, 1.e6, true);
    queries.open(device, 8, 1.e6, true);
    check(probe.created == 3 && probe.destroyed == 1, "Timestamp pools did not retain their generation");
    auto discarded = queries.prepare(1, true);
    discarded.passNames->push_back("unsubmitted");
    check(!queries.oldest(), "Canceled recording acquired a ticket");
    auto passes = queries.prepare(1, true);
    check(passes.passNames && passes.passNames->empty() && passes.maximumTimedPasses == 64, "Stale pass list");
    *passes.passNames = {"depth", "fog"};
    queries.submitted(1, {3, Path::Subpasses, 71, true});
    const auto main = queries.prepare(0, false);
    check(main.pool != passes.pool && !main.passNames && !main.maximumTimedPasses, "Frame slot alias");
    queries.submitted(0, {4, Path::DynamicRendering, 72, true});
    bool rejected = false;
    try { queries.prepare(1, false); } catch (const std::logic_error&) { rejected = true; }
    check(rejected && queries.oldest() == 1, "Pending timestamps overwritten or drained out of order");
    const auto first = queries.retire(1);
    check(first && first->complete && first->submission.localSerial == 71 && first->frameMs == 8 &&
              first->shadowMs == 1 && first->sceneMs == 3 && first->postMs == 4,
          "Timestamp valid-bit wrap was not applied");
    check(first->passes.size() == 2 && first->passes[0].name == "depth" &&
              first->passes[0].milliseconds == 1 && first->passes[1].milliseconds < 0, "Missing pass availability");
    check(!queries.retire(1) && queries.oldest() == 0, "Duplicate retirement");
    probe.partial = true;
    const auto next = queries.retire(0);
    check(next && !next->complete && next->frameMs == 8 && next->sceneMs < 0 && !queries.oldest(),
          "Inspector needs the outer interval, CLI requires all four marks");
    GpuTimingHistory history;
    history.add(*next, true);
    check(history.totals().samples == 0, "Partial sample entered CLI history");
    history.add(*first, true);
    check(history.passes().size() == 1 && history.passes()[0].name == "depth" &&
              std::string(history.pathName(Path::Traditional)) == "subpasses", "Incorrect aggregation");
    queries.close();
    probe.fullRange = true;
    probe.partial = false;
    queries.open(device, 64, 1.e6, false);
    queries.prepare(0, false);
    queries.submitted(0, {5, Path::Traditional});
    auto last = queries.retire(0);
    check(last && last->frameMs == 8 && probe.reads == 4, "Full-range timestamp wrap");
    last->frameMs = 12;
    for (int i = 0; i < 8192; ++i) history.add(*last, false);
    check(history.totals().samples == 8193 && history.totals().frameMinMs == 8 &&
              history.totals().frameSamplesMs.size() == 8192 && history.totals().frameSamplesMs.front() == 12 &&
              std::string(history.pathName(Path::Traditional)) == "mixed", "Bounded timing series");
}
} // namespace

int main() try {
    run();
    check(probe.destroyed == probe.created, "Timestamp leak");
    std::cout << "View query slots, partial availability, wrap and timing history passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
