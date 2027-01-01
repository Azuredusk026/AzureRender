#pragma once

#include "ui/localization/Localization.hpp"
#include <algorithm>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace azurerender {

enum class PaletteKind { Command, Panel, Node, Asset };

struct PaletteItem {
    PaletteKind kind;
    std::string id, title, detail, disabled;
};

// Build once on opening the palette. Only the match list changes while typing.
class CommandSearch {
public:
    void clear() {
        rows_.clear();
        matches_.clear();
    }
    void add(PaletteKind kind, std::string id, const std::string& label, std::string detail = {},
             const char* disabled = nullptr, std::string aliases = {}) {
        const bool translate = kind == PaletteKind::Command || kind == PaletteKind::Panel;
        const auto other = ui::language() == ui::Language::English ? ui::Language::TraditionalChinese : ui::Language::English;
        if (translate) {
            aliases += " " + std::string(ui::translate(label.c_str(), ui::Language::Chinese));
            if (ui::language() == ui::Language::Chinese)
                aliases += " " + std::string(ui::translate(label.c_str(), ui::Language::TraditionalChinese));
        }
        PaletteItem item{kind, std::move(id), translate ? ui::tr(label.c_str()) : label,
                         std::move(detail), disabled ? disabled : ""};
        auto title = normalize(item.title);
        auto alternate = translate ? normalize(ui::translate(label.c_str(), other)) : std::string();
        if (alternate == title) alternate.clear();
        auto identity = normalize(item.id);
        auto keywords = normalize(item.detail + " " + aliases);
        rows_.push_back({std::move(item), std::move(title), std::move(alternate),
                         std::move(identity), std::move(keywords)});
    }

    void filter(std::string_view query) {
        const auto key = normalize(query);
        matches_.clear();
        for (std::size_t index = 0; index < rows_.size(); ++index) {
            const auto& row = rows_[index];
            int score = 0;
            if (!key.empty()) {
                score = std::min({rank(row.title, key), rank(row.alternate, key),
                                  rank(row.identity, key, 8), rank(row.keywords, key, 34)});
                if (score == noMatch) continue;
            }
            matches_.emplace_back(score, index);
        }
        if (!key.empty()) std::sort(matches_.begin(), matches_.end());
    }
    std::size_t size() const { return matches_.size(); }
    const PaletteItem& at(std::size_t index) const { return rows_.at(matches_.at(index).second).item; }

private:
    struct Row {
        PaletteItem item;
        std::string title, alternate, identity, keywords;
    };
    std::vector<Row> rows_;
    std::vector<std::pair<int, std::size_t>> matches_;
    static constexpr int noMatch = std::numeric_limits<int>::max();

    static std::string normalize(std::string_view text) {
        std::string result;
        result.reserve(text.size());
        for (auto c : text) {
            if (c == ' ' || c == '\t' || c == '-' || c == '_') continue;
            result += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
        }
        return result;
    }

    static int rank(std::string_view text, std::string_view key, int penalty = 0) {
        if (text.size() < key.size()) return noMatch;
        if (text == key) return penalty;
        const auto length = static_cast<int>(std::min<std::size_t>(24, text.size() - key.size()));
        const auto contiguous = text.find(key);
        if (contiguous != text.npos) return penalty + (contiguous ? 48 : 12) + length;

        // Match complete UTF-8 characters. Bytes from two different Han
        // characters must never combine into a hit for a third character.
        std::size_t first = 0, offset = 0;
        while (!key.empty()) {
            std::size_t bytes = 1;
            while (bytes < key.size() && (static_cast<unsigned char>(key[bytes]) & 0xc0) == 0x80) ++bytes;
            const auto pos = text.find(key.substr(0, bytes), offset);
            if (pos == text.npos) return noMatch;
            if (!offset) first = pos;
            offset = pos + bytes;
            key.remove_prefix(bytes);
        }
        return penalty + 90 + length + static_cast<int>(std::min<std::size_t>(60, first + offset));
    }
};
}
