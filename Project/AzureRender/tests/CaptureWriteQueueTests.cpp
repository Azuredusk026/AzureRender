#include "app/CaptureWriteQueue.hpp"
#include <atomic>
#include <iostream>
#include <stdexcept>

namespace {
using azurerender::CaptureWriteQueue;

void expect(bool ok) {
    if (!ok) throw std::runtime_error("Capture queue contract failed");
}

template<class Action>
void rejected(Action action) {
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Expected a writer failure");
}
}

int main() try {
    static_assert(CaptureWriteQueue::writerCount(nullptr) == 1);
    static_assert(CaptureWriteQueue::writerCount("4") == 4);
    static_assert(CaptureWriteQueue::writerCount("5") == 1);
    static_assert(CaptureWriteQueue::writerCount("22") == 1);
    rejected([] { CaptureWriteQueue bad(0); });
    rejected([] { CaptureWriteQueue bad(1, 0); });
    std::atomic<unsigned> finished{0};
    const auto write = [&] { ++finished; };
    CaptureWriteQueue queue(3, 10);
    queue.submit(4, write);
    queue.submit(5, write);
    expect(queue.pending() && !queue.complete() && queue.heldBytes() == 9);
    queue.submit(3, write);
    expect(queue.heldBytes() == 8 && finished >= 1);
    queue.submit(15, write);
    expect(queue.heldBytes() == 15 && finished >= 3);
    queue.submit(1, write);
    queue.submit(1, write);
    queue.submit(1, write);
    queue.submit(1, write);
    expect(queue.heldBytes() == 3 && finished >= 5);
    queue.finish();
    expect(finished == 8 && queue.complete() && queue.heldBytes() == 0);
    rejected([&] { queue.submit(0, write); });
    {
        CaptureWriteQueue serial;
        serial.submit(4, write);
        serial.submit(4, write);
        expect(finished >= 9 && serial.heldBytes() == 4);
    }
    expect(finished == 10);
    CaptureWriteQueue failure(3);
    failure.submit(5, [] { throw std::runtime_error("write failed"); });
    failure.submit(5, write);
    failure.submit(5, write);
    rejected([&] { failure.submit(5, write); });
    expect(finished == 12 && !failure.pending() && !failure.complete());
    rejected([&] { failure.finish(); });
    rejected([&] { failure.submit(1, write); });
    std::cout << "CaptureWriteQueue tests passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
