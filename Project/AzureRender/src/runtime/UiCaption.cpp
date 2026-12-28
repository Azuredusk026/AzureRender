#include "runtime/UiCaption.hpp"
#include <RmlUi/Core/StringUtilities.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using View = std::string_view;
void require(bool ok, const char* message) {
    if (!ok) throw std::invalid_argument(message);
}
double decimal(View raw, double high) {
    require(!raw.empty(), "Missing caption parameter");
    double value = 0;
    const auto parsed = std::from_chars(raw.data(), raw.data()+raw.size(), value, std::chars_format::fixed);
    require(parsed.ec == std::errc{} && parsed.ptr == raw.data()+raw.size() && value >= 0 && value <= high,
            "Invalid caption duration or displacement");
    return value;
}

unsigned scalar(View input, std::size_t& index) {
    const unsigned lead = static_cast<unsigned char>(input[index++]);
    if (lead < 128) {
        require(lead == 9 || lead == 10 || lead == 13 || lead >= 32, "Control character in caption");
        return lead;
    }
    require(lead >= 194 && lead < 245, "Invalid caption UTF-8 lead");
    const unsigned length = lead < 224 ? 1 : lead < 240 ? 2 : 3;
    unsigned value = lead & (63u >> length);
    for (unsigned i=0; i<length; ++i) {
        require(index < input.size(), "Truncated caption UTF-8");
        const auto byte = static_cast<unsigned char>(input[index++]);
        require((byte & 192u) == 128u, "Invalid caption UTF-8 continuation");
        value = (value << 6) | (byte & 63u);
    }
    require(value <= 0x10ffff && (value < 0xd800 || value > 0xdfff) &&
            (length != 2 || value >= 2048) && (length != 3 || value >= 65536), "Invalid Unicode scalar");
    return value;
}
bool combining(unsigned c) {
    return (c >= 0x300 && c <= 0x36f) || (c >= 0xfe00 && c <= 0xfe0f) ||
           (c >= 0x1f3fb && c <= 0x1f3ff) || (c >= 0x3099 && c <= 0x309a) || c == 0x200d;
}
std::string escaped(const std::string& text) { return Rml::StringUtilities::EncodeRml(text); }
}

UiCaption::UiCaption(View source, const Fields& fields, std::vector<std::string>* references) {
    require(source.size() <= 65536 && fields.size() <= 256, "Caption input exceeds limits");
    std::vector<std::pair<View, Style>> stack;
    Style style;
    double pause = 0;
    std::size_t start = 0;
    bool joined = false;
    auto flush = [&] {
        if (text_.size() == start) return;
        require(spans_.size() < 512, "Too many caption spans");
        spans_.push_back({start, text_.size(), style});
        start = text_.size();
    };
    auto add = [&](View value) {
        require(value.size() <= 65536 - text_.size(), "Expanded caption exceeds 64 KiB");
        for (std::size_t offset = 0; offset < value.size();) {
            const auto cp = scalar(value, offset);
            const auto end = text_.size() + offset;
            if (!glyphs_.empty() && (combining(cp) || joined)) glyphs_.back().end = end;
            else glyphs_.push_back({end,pause});
            joined = cp == 0x200d;
        }
        text_.append(value);
    };
    for (std::size_t i = 0; i < source.size();) {
        if (source[i] != '[' && source[i] != '{') {
            const auto j = source.find_first_of("[{", i);
            const auto end = j == View::npos ? source.size() : j;
            add(source.substr(i,end-i));
            i = end;
            continue;
        }
        if (i+1 < source.size() && source[i] == source[i+1]) {
            add(source.substr(i,1));
            i += 2;
            continue;
        }
        const bool field = source[i] == '{';
        const auto end = source.find(field ? '}' : ']', i+1);
        require(end != View::npos && end-i <= 272, "Unterminated or oversized caption token");
        const auto token = source.substr(i+1,end-i-1);
        i = end+1;
        if (field) {
            auto value = fields.find(std::string(token));
            if (references) {
                references->emplace_back(token);
                if (value == fields.end()) continue;
            }
            if (value == fields.end()) throw std::invalid_argument("Unknown caption variable: " + std::string(token));
            add(value->second);
            continue;
        }
        if (!token.empty() && token.front() == '/') {
            require(!stack.empty() && token.substr(1) == stack.back().first, "Mismatched caption tag");
            flush();
            style = std::move(stack.back().second);
            stack.pop_back();
            continue;
        }
        const auto split = token.find('=');
        const auto name = token.substr(0,split);
        const auto arg = split == View::npos ? View{} : token.substr(split+1);
        if (name == "pause") {
            pause += decimal(arg, 60);
            require(pause <= 3600, "Too many caption pauses");
            continue;
        }
        require(stack.size() < 16, "Caption nesting exceeds 16");
        flush();
        stack.emplace_back(name,style);
        if (name == "b" && split == View::npos) style.bold = true;
        else if (name == "color") {
            require(arg.size() == 7 && arg.front() == '#' &&
                    arg.find_first_not_of("0123456789abcdefABCDEF",1) == View::npos, "Expected #RRGGBB");
            style.color = arg;
        } else if (name == "ruby") {
            require(!arg.empty() && arg.size() <= 128 && style.ruby.empty(), "Invalid ruby annotation");
            for (std::size_t offset = 0; offset < arg.size();) scalar(arg,offset);
            style.ruby = arg;
        } else if (name == "shake") {
            style.shake = decimal(arg,12);
            animated_ = true;
        } else throw std::invalid_argument("Unknown caption tag: " + std::string(name));
    }
    require(stack.empty(), "Unclosed caption tag");
    flush();
}

double UiCaption::duration(double speed) const {
    require(speed > 0 && speed <= 1000, "Invalid caption speed");
    return glyphs_.empty() ? 0 : glyphs_.back().pause + size()/speed;
}

unsigned UiCaption::visible(double seconds, double speed) const {
    require(seconds >= 0 && seconds <= 86400 && speed >= 0 && speed <= 1000, "Invalid caption clock");
    if (speed == 0) return size();
    unsigned low = 0, high = size();
    while (low < high) {
        const auto mid = low + (high-low)/2;
        if (seconds + 1e-9 >= glyphs_[mid].pause + (mid+1)/speed) low = mid+1;
        else high = mid;
    }
    return low;
}

std::string UiCaption::markup(unsigned count, double seconds) const {
    require(count <= size() && seconds >= 0 && seconds <= 86400, "Invalid caption sample");
    const auto end = count ? glyphs_[count-1].end : 0;
    std::string result;
    // The unread tail participates in layout, preventing line reflow during reveal.
    for (const auto& run : spans_) {
        const auto& style = run.style;
        const auto at = std::clamp(end, run.start, run.end);
        std::string css;
        if (!style.color.empty()) css += "color:" + style.color + ";";
        if (style.bold) {
            const auto ink = style.color.empty() ? std::string("#fff3df") : style.color;
            css += "font-weight:bold;font-effect:outline(1px " + ink + ");";
        }
        if (!style.ruby.empty()) css += "display:inline-block;position:relative;";
        if (style.shake > 0) {
            const double t = std::floor(seconds*24) + static_cast<double>(run.start);
            css += "position:relative;left:" + std::to_string(std::round(std::sin(t*2.21)*style.shake)) +
                   "dp;top:" + std::to_string(std::round(std::sin(t*1.79)*style.shake)) + "dp;";
        }
        if (!css.empty()) result += "<span style=\"" + css + "\">";
        if (at > run.start && !style.ruby.empty()) {
            result += "<span style=\"position:absolute;left:0%;bottom:85%;width:100%;text-align:center;"
                      "font-size:52%;line-height:1;white-space:nowrap;\">" + escaped(style.ruby) + "</span>";
        }
        result += escaped(text_.substr(run.start, at-run.start));
        if (at < run.end) result += "<span style=\"opacity:0;\">" + escaped(text_.substr(at,run.end-at)) + "</span>";
        if (!css.empty()) result += "</span>";
    }
    return result;
}
}
