#pragma once
#include "runtime/Layered2DFrame.hpp"
#include <array>
#include <nlohmann/json.hpp>

namespace azurerender::story {
// Role names are independent of the RML skin. The actor frame maps stage
// coordinates; every other box is relative to a full-screen UI container.
struct StoryLayout {
    using Json=nlohmann::json;
    using Rect=Layered2DFrame::Rect;
    enum Role : unsigned { Dialog, Actors, Choices, Save, Load, Count };
    struct Definition {
        const char* name;
        const char* element;
        Rect box;
    };
    static constexpr std::array<Definition,Count> roles{{
        {"dialog","vn-plate",{0,.74F,1,.26F}},
        {"actors","",{.25F,0,.5F,1}},
        {"choices","choices",{.66F,.13F,.30F,.57F}},
        {"save","vn-save",{.792F,.753F,.068F,.052F}},
        {"load","vn-load",{.869F,.753F,.071F,.052F}}
    }};
    Rect reference=roles[Actors].box;
    std::array<Rect,Count> boxes{};
    std::array<std::string,Count> targets;
    std::array<bool,Count> authored{};
    double fontScale=1, panelOpacity=1;
    explicit StoryLayout(const Json& document);
    static Json current(const Json& document, Role role);
    static void style(Json& document, const Json& parameters);
    static void edit(Json& document, const Json& parameters);
};
} // namespace azurerender::story
