#include "assets/GltfPrewarm.hpp"
#include "assets/AssetDecodeBatch.hpp"
#include "assets/MaterialPixelStorage.hpp"

#include <chrono>
#include <filesystem>
#include <set>
#include <stdexcept>

namespace azurerender {
GltfPrewarm::GltfPrewarm(std::vector<std::string> paths) {
    pending_ = std::async(std::launch::async, [this, paths = std::move(paths)] {
        Meshes meshes;
        ImmutableBytePool pool;
        std::vector<std::string> sources;
        std::set<std::string> seen;
        for (const auto& path : paths) {
            const auto key = std::filesystem::u8path(path).lexically_normal().generic_u8string();
            if (seen.insert(key).second) sources.push_back(key);
        }
        const auto check = [&] {
            if (cancelled_.load(std::memory_order_relaxed)) throw std::runtime_error("Mesh prewarm cancelled");
        };
        // Decoders own the import document. Intern large material payloads in
        // source order so identical textures still share one compressed copy.
        detail::decodeAssetWindow(sources.size(), detail::decodeConcurrency(2), 0, [&](std::size_t i) {
            check();
            return std::make_shared<LoadedAsset>(loadGltfAsset(sources[i]));
        }, [&](std::size_t i, std::shared_ptr<LoadedAsset> mesh) {
            for (auto& material : mesh->materials) {
                check();
                prepareMaterialPixels(material, pool);
            }
            meshes.emplace(sources[i], std::move(mesh));
        });
        return meshes;
    });
}

GltfPrewarm::~GltfPrewarm() {
    cancelled_.store(true, std::memory_order_relaxed);
    if (pending_.valid()) pending_.wait();
}

const GltfPrewarm::Meshes* GltfPrewarm::poll() {
    if (failure_) std::rethrow_exception(failure_);
    if (pending_.valid()) {
        if (pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
        try {
            result_ = pending_.get();
        } catch (...) {
            failure_ = std::current_exception();
            throw;
        }
    }
    return &result_;
}
} // namespace azurerender
