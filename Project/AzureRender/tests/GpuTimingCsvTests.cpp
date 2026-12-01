#include "app/GpuTimingCsv.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace {
namespace fs = std::filesystem;
constexpr auto header = "frame,renderPath,shadowMs,sceneMs,postProcessMs,frameMs\n";

void check(bool condition, const char* description) {
    if (!condition) throw std::runtime_error(description);
}

std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void cleanup(const fs::path& root) {
    std::error_code ignored;
    for (const auto* file : {"timing.csv", "short.csv", "empty.csv", "unavailable.csv", "blocked.csv"}) {
        fs::remove(root / file, ignored);
    }
    fs::remove(root, ignored);
}

std::string row(unsigned frame, const char* renderPath = "character") {
    return std::to_string(frame) + "," + renderPath + ",1.125000,2.250000,0.031250,3.406250\n";
}

void append(azurerender::GpuTimingCsv& writer, unsigned frame, const char* renderPath = "character") {
    writer.append(frame, renderPath, 1.125, 2.25, .03125, 3.40625);
}
}

int main() {
    const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("azure-gpu-timing-csv-" + std::to_string(token));
    if (!fs::create_directory(root)) return 1;
    try {
        const auto file = root / "timing.csv";
        std::ofstream(file, std::ios::binary) << "stale\n";
        azurerender::GpuTimingCsv writer(file);
        check(read(file) == "stale\n", "writer must open lazily");
        append(writer, 1);
        std::string expected = header + row(1);
        check(read(file) == expected, "initial row is visible to live readers");
        std::ifstream live(file, std::ios::binary);
        live.seekg(0, std::ios::end);
        for (unsigned i = 2; i <= 15; ++i) append(writer, i);
        check(read(file) == expected, "intermediate rows are buffered");
        append(writer, 16);
        std::string batch;
        for (unsigned i = 2; i <= 16; ++i) batch += row(i);
        check(std::string(std::istreambuf_iterator<char>(live), {}) == batch,
              "a reader opened during play sees complete batches");
        expected += batch;
        append(writer, 17, "forward");
        writer.finish();
        writer.finish();
        append(writer, 18);
        check(read(file) == expected + row(17, "forward") && !writer.failed(),
              "shutdown publishes the final row without another header");
        live.close();

        const auto shortFile = root / "short.csv";
        { azurerender::GpuTimingCsv shortRun(shortFile); append(shortRun, 1); append(shortRun, 2); }
        check(read(shortFile) == header + row(1) + row(2), "scope exit drains a short recording");

        const auto emptyFile = root / "empty.csv";
        azurerender::GpuTimingCsv idle(emptyFile);
        idle.finish();
        check(!fs::exists(emptyFile), "no samples leave no file");

        const auto unavailable = root / "unavailable.csv";
        fs::create_directory(unavailable);
        azurerender::GpuTimingCsv rejected(unavailable);
        append(rejected, 1);
        check(rejected.failed(), "unwritable output records an error");
        fs::remove(unavailable);
        append(rejected, 2);
        rejected.finish();
        check(rejected.failed() && !fs::exists(unavailable), "failure never creates a partial recording with a later first row");
#ifdef _WIN32
        const auto blockedFile = root / "blocked.csv";
        azurerender::GpuTimingCsv blocked(blockedFile);
        append(blocked, 1);
        OVERLAPPED range{};
        range.Offset = static_cast<DWORD>(fs::file_size(blockedFile));
        const auto other = CreateFileW(blockedFile.c_str(), GENERIC_READ | GENERIC_WRITE,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
        check(other != INVALID_HANDLE_VALUE, "a second handle can open a live CSV");
        const bool locked = LockFileEx(other, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                                       0, 4096, 0, &range) != FALSE;
        if (locked) {
            for (unsigned i = 2; i <= 16; ++i) append(blocked, i);
            blocked.finish();
        }
        CloseHandle(other);
        check(locked && blocked.failed() && read(blockedFile) == header + row(1),
              "a failed flush retains the published prefix and records a write failure");
#else
        if (fs::exists("/dev/full")) {
            azurerender::GpuTimingCsv full("/dev/full");
            append(full, 1);
            full.finish();
            check(full.failed(), "post-open flush failure is retained");
        }
#endif
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        cleanup(root);
        return 1;
    }
    cleanup(root);
    std::cout << "GPU timing CSV checks passed\n";
}
