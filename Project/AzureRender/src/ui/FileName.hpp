#pragma once
#include <string>
#include <string_view>

namespace azurerender::ui {

// A new entry is one Windows filename, never a path or device alias.
inline bool safeFileName(std::string_view name, std::string_view extension = {}) {
    if (name.empty() || name.size() > 240 || name.front() == ' ' || name.front() == '.' ||
        name.back() == ' ' || name.back() == '.' || name.find_first_of("<>:\"/\\|?*") != name.npos)
        return false;
    for (const unsigned char c : name) if (c < 32 || c == 127) return false;
    auto upper = [](std::string_view value) {
        std::string result(value);
        for (char& c : result) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        return result;
    };
    if (!extension.empty() && (name.size() <= extension.size() ||
        upper(name.substr(name.size() - extension.size())) != upper(extension))) return false;
    auto stem = upper(name.substr(0, name.find('.')));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (stem == "CON" || stem == "NUL" || stem == "PRN" || stem == "AUX" ||
        stem == "CONIN$" || stem == "CONOUT$") return false;
    if (stem.rfind("COM", 0) == 0 || stem.rfind("LPT", 0) == 0) {
        const auto n = stem.substr(3);
        if ((n.size() == 1 && n[0] >= '0' && n[0] <= '9') || n == "¹" || n == "²" || n == "³") return false;
    }
    return true;
}

} // namespace azurerender::ui
