#pragma once
#include <cstdint>
#include <string>

namespace azurerender {
class GameUi;

// Optional main-thread client of a mounted, read-only stage. The host owns
// the UI context. The client owns its preview model and never keeps a pointer
// to the document. Implementations can request a clean DOM after a reset.
class GameUiPreview {
public:
    virtual ~GameUiPreview() = default;
    virtual std::uint64_t revision() const = 0;
    virtual void apply(GameUi& target, bool mounted) = 0;
    virtual void failed(const std::string& reason) = 0;
};
} // namespace azurerender
