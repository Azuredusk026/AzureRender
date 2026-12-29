#pragma once

#include "narrative/Stage.hpp"
#include <functional>

namespace azurerender {
class GameUi;
namespace narrative {

// One skin instance per mounted document. The provider returns the current
// UI for this call only. Choice ids stay stable across conditional filtering.
class OverlaySkin final : public IPresentationSkin {
public:
    using Provider = std::function<GameUi&()>;
    OverlaySkin(const nlohmann::json& configuration, Provider provider);
    void show(const DialoguePage&) override;
    std::string selected() const override;
private:
    Provider provider_;
    std::string root_, speaker_, text_, advance_, choices_, row_;
    std::string node_;
    std::vector<std::string> options_;
    bool initialized_ = false;
};
}
} // namespace azurerender
