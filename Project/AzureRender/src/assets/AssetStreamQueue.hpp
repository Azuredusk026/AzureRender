#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace azurerender {

// Workers own immutable input snapshots and produce independent byte buffers.
// The owner pumps uploads in submission order. A slice expires on return.
class AssetStreamQueue final {
public:
    struct Limits {
        std::size_t workers = 2;
        std::size_t jobs = 4096;
        std::size_t decodedBytes = 512u * 1024 * 1024;
        std::size_t frameBytes = 8u * 1024 * 1024;
    };
    struct Slice {
        const std::uint8_t* data;
        std::size_t offset, bytes, total;
        bool last() const noexcept { return offset + bytes == total; }
    };
    using Decode = std::function<std::vector<std::uint8_t>()>;
    using Upload = std::function<void(Slice)>;

    explicit AssetStreamQueue(Limits limits);
    ~AssetStreamQueue();
    AssetStreamQueue(const AssetStreamQueue&) = delete;
    AssetStreamQueue& operator=(const AssetStreamQueue&) = delete;

    // Sizes are exact, including mip levels. Consumers specify an indivisible
    // unit (for example a texel). Reject over-budget work before dispatch.
    void enqueue(std::size_t bytes, std::size_t unit, Decode decode, Upload upload);
    // Never waits for a decoder. An error poisons this batch until destruction.
    std::size_t pump();
    bool empty() const;
    std::size_t peakDecodedBytes() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace azurerender
