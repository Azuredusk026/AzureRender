#include "ui/localization/Localization.hpp"
#include <array>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace azurerender::ui {
namespace {
Language current = Language::English;

// The original Chinese lookup keys and former English captions remain valid.
struct Translation {
    const char* source;
    const char* english;
    const char* traditional;
    const char* alias = nullptr;
};
constexpr Translation translations[] = {
#include "Catalog.inc"
};

using Entry = std::array<std::string, 3>;
using Catalog = std::map<std::string, Entry, std::less<>>;
Catalog& catalog() {
    static Catalog values = [] {
        Catalog result;
        for (const auto& row : translations) {
            const Entry entry{row.english, row.traditional, row.source};
            result.emplace(row.source, entry);
            result.emplace(row.english, entry);
        }
        // Existing keys have priority when different terms share a translation.
        for (const auto& row : translations) {
            const Entry entry{row.english, row.traditional, row.source};
            result.try_emplace(row.traditional, entry);
            if (row.alias) result.try_emplace(row.alias, entry);
        }
        return result;
    }();
    return values;
}
}

void setLanguage(Language value) {
    if (value != Language::English && value != Language::TraditionalChinese && value != Language::Chinese)
        throw std::invalid_argument("Unknown UI language");
    current = value;
}

Language language() { return current; }

const char* tr(const char* text) { return translate(text, current); }

const char* translate(const char* text, Language target) {
    if (!text) return nullptr;
    auto& values = catalog();
    auto found = values.find(text);
    if (found == values.end()) {
        const std::string_view source(text);
        const auto suffix = source.find("##");
        if (suffix != source.npos) {
            const auto base = values.find(source.substr(0, suffix));
            if (base != values.end()) {
                auto entry = base->second;
                for (auto& caption : entry) caption.append(source.substr(suffix));
                found = values.emplace(text, std::move(entry)).first;
            }
        }
    }
    return found == values.end() ? text : found->second.at(static_cast<unsigned>(target)).c_str();
}
}
