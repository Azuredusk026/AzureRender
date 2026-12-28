#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace azurerender {
// One parsed line can be sampled in either direction. Fields never enter the
// tag parser. The plain representation doubles as a transcript and save label.
class UiCaption {
public:
    using Fields = std::unordered_map<std::string, std::string>;
    // Authoring can collect references (including unresolved names) using the
    // exact escape and tag rules of the player. Playback always requires a value.
    UiCaption(std::string_view source, const Fields& fields, std::vector<std::string>* references = nullptr);
    const std::string& text() const { return text_; }
    unsigned size() const { return static_cast<unsigned>(glyphs_.size()); }
    double duration(double speed) const;
    unsigned visible(double seconds, double speed) const;
    std::string markup(unsigned count, double seconds) const;
    bool animated() const { return animated_; }
private:
    struct Style {
        std::string color, ruby;
        double shake = 0;
        bool bold = false;
    };
    struct Span {
        std::size_t start, end;
        Style style;
    };
    struct Glyph { std::size_t end; double pause; };
    std::string text_;
    std::vector<Span> spans_;
    std::vector<Glyph> glyphs_;
    bool animated_ = false;
};
}
