#pragma once
#include "assets/AssetDecodeBatch.hpp"
#include <cstddef>
#include <stdexcept>
#include <string_view>

namespace azurerender::gltf {

// A callback's image and input buffer may move before parsing finishes.
// Retain bounded encoded inputs only. Other documents continue synchronously.
class GltfImageBatch final {
public:
    struct Request {
        int index, width, height;
        std::vector<unsigned char> bytes;
    };

    GltfImageBatch() = default;
    GltfImageBatch(const GltfImageBatch&) = delete;
    GltfImageBatch& operator=(const GltfImageBatch&) = delete;
    ~GltfImageBatch() { release(); }

    void enable(const char* mode) noexcept {
        enabled_ = mode && std::string_view(mode) == "1";
    }

    bool collect(int index, int width, int height, const unsigned char* bytes, std::size_t size) {
        if (!enabled_ || index < 4 || size < 64 * 1024 || size > maxBytes - retained_
            || queue_.size() >= 128 || !bytes) return false;
        if (!owned_) {
            if (occupied_.test_and_set(std::memory_order_acquire)) return false;
            owned_ = true;
        }
        if (!queue_.empty() && index <= queue_.back().index)
            throw std::invalid_argument("glTF image callbacks are out of order");
        queue_.push_back({index, width, height, {bytes, bytes + size}});
        retained_ += size;
        return true;
    }

    std::size_t size() const noexcept { return queue_.size(); }

    template<class Decode>
    void complete(const Decode& process) {
        if (queue_.empty()) return;
        try {
            detail::decodeAssetBatch(queue_.size(), detail::decodeConcurrency(4),
                [&](std::size_t i) { process(i, static_cast<const Request&>(queue_[i])); });
        } catch (...) {
            release();
            throw;
        }
        release();
    }

private:
    static constexpr std::size_t maxBytes = 128U * 1024 * 1024;
    inline static std::atomic_flag occupied_ = ATOMIC_FLAG_INIT;
    bool enabled_ = false, owned_ = false;
    std::size_t retained_ = 0;
    std::vector<Request> queue_;

    void release() noexcept {
        if (!owned_) return;
        queue_.clear();
        retained_ = 0;
        occupied_.clear(std::memory_order_release);
        owned_ = false;
    }
};

} // namespace azurerender::gltf
