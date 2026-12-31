#pragma once

#include <atomic>
#include <exception>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct LoadedAsset;

namespace azurerender {

// Owns path snapshots only. No renderer state or device handle may escape to
// the workers. Poll and destruction are serialized by the loading owner.
class GltfPrewarm final {
public:
    using Meshes = std::map<std::string, std::shared_ptr<const LoadedAsset>>;
    explicit GltfPrewarm(std::vector<std::string> paths);
    ~GltfPrewarm();
    GltfPrewarm(const GltfPrewarm&) = delete;
    GltfPrewarm& operator=(const GltfPrewarm&) = delete;

    const Meshes* poll();

private:
    std::atomic<bool> cancelled_{false};
    std::future<Meshes> pending_;
    std::exception_ptr failure_;
    Meshes result_;
};
} // namespace azurerender
