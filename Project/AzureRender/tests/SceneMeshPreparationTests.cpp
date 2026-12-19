#include "scenes/SceneMeshPreparation.hpp"
#include "app/FramePreparationPolicy.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    try {
        using azurerender::prepareSceneMeshes;
        using azurerender::parallelScenePreparation;
        static_assert(parallelScenePreparation(false,nullptr));
        static_assert(parallelScenePreparation(false,"0"));
        static_assert(!parallelScenePreparation(true,nullptr));
        static_assert(!parallelScenePreparation(true,""));
        static_assert(!parallelScenePreparation(true,"10"));
        static_assert(parallelScenePreparation(true,"1"));
        azurerender::RecordingWorkerPool workers(1);
        const auto owner = std::this_thread::get_id();
        std::vector<int> prepared;
        std::promise<void> secondRead;
        auto readReady = secondRead.get_future();
        prepareSceneMeshes(3, &workers, [&](std::size_t i) {
            if (i == 1) {
                check(std::this_thread::get_id() != owner, "the next mesh must be decoded off the caller");
                secondRead.set_value();
            }
            return int(i) + 10;
        }, [&](std::size_t i, int value) {
            check(std::this_thread::get_id() == owner, "scene mutation belongs to the caller");
            if (i == 0) check(readReady.wait_for(std::chrono::seconds(4)) == std::future_status::ready,
                              "decoding overlaps caller preparation");
            prepared.push_back(value);
        });
        check(prepared == std::vector<int>{10,11,12}, "resources publish in source order");

        prepared.clear();
        azurerender::RecordingWorkerPool parallel(4);
        std::atomic<int> decoding{0};
        std::promise<void> concurrent;
        auto ready = concurrent.get_future();
        std::vector<unsigned> calls(9);
        prepareSceneMeshes(9, &parallel, [&](std::size_t i) {
            ++calls[i];
            if (i >= 1 && i <= 3 && ++decoding == 3) concurrent.set_value();
            if (i == 4 && calls[i] == 1) throw std::runtime_error("retry");
            if (i == 4) check(std::this_thread::get_id() == owner, "retry runs on owner");
            return int(i);
        }, [&](std::size_t i, int value) {
            if (i == 0) check(ready.wait_for(std::chrono::seconds(3)) == std::future_status::ready,
                              "three decodes overlap the first publication");
            check(std::this_thread::get_id() == owner && i == prepared.size() && value == int(i),
                  "wide read-ahead preserves publication order");
            prepared.push_back(value);
        });
        check(calls == std::vector<unsigned>{1,1,1,1,2,1,1,1,1}, "one ordered retry in a wide batch");
        check(prepared.size() == 9, "the final partial batch is published");
        prepared.clear();
        std::array<std::atomic<unsigned>, 2> attempts{};
        prepareSceneMeshes(2, &workers, [&](std::size_t i) {
            if (++attempts[i] == 1 && i == 1) throw std::runtime_error("speculative read failed");
            check(std::this_thread::get_id() == owner, "retry uses the ordinary caller path");
            return int(i);
        }, [&](std::size_t, int value) { prepared.push_back(value); });
        check(attempts[0] == 1 && attempts[1] == 2 && prepared == std::vector<int>{0,1},
              "speculative failure gets one ordered retry");

        prepared.clear();
        bool rejected = false;
        try {
            prepareSceneMeshes(3, &workers, [](std::size_t i) {
                if (i == 1) throw std::runtime_error("invalid mesh");
                return int(i);
            }, [&](std::size_t, int value) { prepared.push_back(value); });
        } catch (const std::runtime_error& error) {
            rejected = std::string(error.what()) == "invalid mesh";
        }
        check(rejected && prepared == std::vector<int>{0}, "a truly invalid mesh fails before later resources publish");

        prepared.clear();
        prepareSceneMeshes(2, nullptr, [&](std::size_t i) {
            check(std::this_thread::get_id() == owner, "no worker means serial decoding");
            return int(i);
        }, [&](std::size_t, int value) { prepared.push_back(value); });
        check(prepared == std::vector<int>{0,1}, "the serial path preserves order");
        prepareSceneMeshes(0, &workers, [](std::size_t) -> int {throw std::logic_error("empty read");},
                           [](std::size_t, int) {throw std::logic_error("empty prepare");});
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Scene mesh preparation checks passed\n";
}
