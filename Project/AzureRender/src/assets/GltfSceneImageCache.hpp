#pragma once

#include "assets/image/ImageCodec.hpp"
#include <charconv>
#include <list>
#include <memory>
#include <mutex>
#include <string_view>

struct LoadedAsset;
namespace azurerender {

// One blocking scene load owns this optional CPU cache. Decoders may run on
// multiple read-ahead workers. Reads return private storage to each importer,
// and the cache dies only after the workers have joined. No device resources.
class GltfSceneImageCache final {
public:
    struct Statistics {
        std::size_t retainedBytes = 0;
        std::uint64_t hits = 0, reusedBytes = 0;
    };

    static std::size_t budget(const char* text) noexcept {
        if (!text) return 0;
        const std::string_view value(text);
        unsigned mib = 0;
        const auto end = value.data() + value.size();
        const auto result = std::from_chars(value.data(), end, mib);
        if (result.ec != std::errc{} || result.ptr != end || mib > 512) return 0;
        return std::size_t(mib) * 1024 * 1024;
    }

    explicit GltfSceneImageCache(std::size_t bytes) : budget_(bytes) {}

    DecodedImage decode(std::vector<unsigned char> source) {
        if (source.size() >= budget_) return decodeImageBytes(source);
        std::shared_ptr<const Entry> match;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            match = lookup(source);
            if (match) {
                ++stats_.hits;
                stats_.reusedBytes += match->image.rgba8.size();
            }
        }
        // Decode and copy outside the lock. Concurrent misses are benign.
        if (match) return match->image;
        auto image = decodeImageBytes(source);
        if (image.precision != ImagePrecision::UInt8 || !image.mipLevels.empty() ||
            !image.sourceCompression.empty() || !image.sourceLosses.empty() ||
            !image.rgba16.empty() || !image.rgba32.empty() ||
            image.rgba8.size() > budget_ - source.size()) return image;
        auto entry = std::make_shared<const Entry>(std::move(source), image);
        if (entry->bytes() > budget_) return image;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            if (!lookup(entry->encoded)) {
                while (!recent_.empty() &&
                       (stats_.retainedBytes > budget_ - entry->bytes() || recent_.size() >= 512)) {
                    stats_.retainedBytes -= recent_.back()->bytes();
                    recent_.pop_back();
                }
                recent_.push_front(entry);
                stats_.retainedBytes += entry->bytes();
            }
        }
        return image;
    }

    Statistics statistics() const {
        std::lock_guard<std::mutex> guard(mutex_);
        return stats_;
    }

private:
    struct Entry {
        Entry(std::vector<unsigned char> source, const DecodedImage& pixels)
            : encoded(std::move(source)), image(pixels) {}
        std::size_t bytes() const noexcept { return encoded.capacity() + image.rgba8.capacity(); }
        std::vector<unsigned char> encoded;
        DecodedImage image;
    };

    // Exact encoded bytes identify an image before per-material conversion.
    // Recheck the full source on every hit, including concurrent insertions.
    std::shared_ptr<const Entry> lookup(const std::vector<unsigned char>& source) {
        for (auto it = recent_.begin(); it != recent_.end(); ++it) {
            if ((*it)->encoded != source) continue;
            recent_.splice(recent_.begin(), recent_, it);
            return recent_.front();
        }
        return {};
    }

    const std::size_t budget_;
    mutable std::mutex mutex_;
    Statistics stats_;
    std::list<std::shared_ptr<const Entry>> recent_;
};

[[nodiscard]] LoadedAsset loadSceneGltfAsset(const std::string& path, bool& selfContained,
                                            GltfSceneImageCache* images);

} // namespace azurerender
