#pragma once

#include <filesystem>
#include <memory>

namespace azurerender {
struct Layered2DScene;
struct Layered2DState;
struct LayeredViewSample {
    std::shared_ptr<const Layered2DState> frame;
    double seconds = 0;
};

// An optional authoring source for the existing 2D workbench renderer.
// Only immutable samples cross into the host frame.
class ILayeredViewSource {
public:
    virtual ~ILayeredViewSource() = default;
    virtual std::shared_ptr<const Layered2DScene> bind(const std::filesystem::path&) = 0;
    virtual LayeredViewSample sample() const = 0;
    virtual void reused() noexcept {}
};
} // namespace azurerender
