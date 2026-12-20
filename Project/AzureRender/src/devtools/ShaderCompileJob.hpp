#pragma once
#include "render/IShaderHotReloader.hpp"
#include <atomic>
#include <map>
namespace azurerender {
struct ShaderSourceSnapshot {
    std::map<std::filesystem::path, std::string> files;
    std::string fingerprint;
};
struct ShaderCompileResult {
    bool passed = false, cancelled = false;
    // Empty until this job owns a directory. A failed compilation can still own one.
    ShaderReloadCandidate candidate;
    std::string diagnostic;
};
ShaderSourceSnapshot snapshotShaders(const ShaderReloadOptions&);
// Start at the requested generation and skip directories owned by other jobs.
ShaderCompileResult compileShaderCandidate(const ShaderReloadOptions&, const ShaderSourceSnapshot&,
                                           std::uint64_t generation, const std::atomic<bool>& cancelled);
} // namespace azurerender
