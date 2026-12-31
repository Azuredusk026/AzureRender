#pragma once

#include "scripting/dotnet/ManagedBuildCoordinator.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <string_view>

namespace azurerender::managed_build {
using Json = nlohmann::json;
namespace fs = std::filesystem;

// The SDK file logger emits errors only. Locate the stable code instead of
// depending on a localized "error" prefix or a particular drive letter.
inline Json buildErrors(const fs::path& compiler) {
    auto log = compiler;
    log.replace_extension(".errors");
    auto errors = Json::array();
    if (!fs::is_regular_file(log) ||
        (fs::is_regular_file(compiler) && fs::last_write_time(log) < fs::last_write_time(compiler))) return errors;
    if (fs::file_size(log) > 4 * 1024 * 1024) throw std::runtime_error("Compiler log exceeds 4 MiB");
    std::ifstream input(log, std::ios::binary);
    for (std::string row; errors.size() < 64 && std::getline(input, row);) {
        if (row.rfind("\xef\xbb\xbf", 0) == 0) row.erase(0, 3);
        if (!row.empty() && row.back() == '\r') row.pop_back();
        for (auto end = row.find(':'); end != std::string::npos; end = row.find(':', end + 1)) {
            auto first = end;
            while (first && row[first - 1] >= '0' && row[first - 1] <= '9') --first;
            if (end - first < 3) continue;
            auto begin = first;
            while (begin && row[begin - 1] >= 'A' && row[begin - 1] <= 'Z') --begin;
            const auto prefix = std::string_view(row).substr(begin, first - begin);
            if (prefix != "MSB" && prefix != "NETSDK" && prefix != "CS" && prefix != "NU") continue;
            auto path = row.substr(0, row.rfind(':', begin));
            // The multiprocess logger prepends a project number (e.g.
            // "     1>"), optionally preceded by a timestamp.
            if (const auto marker = path.find('>'); marker != std::string::npos && marker > 0 &&
                path[marker - 1] >= '0' && path[marker - 1] <= '9') path.erase(0, marker + 1);
            path.erase(path.find_last_not_of(" \t") + 1);
            auto line = 1u, column = 0u;
            if (const auto pos = path.rfind('('); pos != std::string::npos && path.back() == ')') {
                const auto* last = path.data() + path.size();
                const auto location = std::from_chars(path.data() + pos + 1, last, line);
                if (location.ptr < last && *location.ptr == ',') std::from_chars(location.ptr + 1, last, column);
                path.resize(pos);
            }
            if (!path.empty()) {
                path.erase(0, path.find_first_not_of(" \t"));
                path.erase(path.find_last_not_of(" \t") + 1);
            }
            if (!fs::u8path(path).is_absolute()) path = log.u8string();
            const auto message = row.find_first_not_of(" \t", end + 1);
            errors.push_back({{"path", path}, {"line", line}, {"code", row.substr(begin, end - begin)},
                              {"message", message == std::string::npos ? "" : row.substr(message, 4096)}});
            if (column) errors.back()["column"] = column;
            break;
        }
    }
    return errors;
}

class BuildProblems final {
public:
    DiagnosticStore active;
    std::vector<StructuredDiagnostic> entries;

    void clear() {
        active = {};
        entries.clear();
    }

    bool replace(const Json& errors, const fs::path& root, const fs::path& project, ManagedBuildHost& host) {
        if (previous_ == errors && !entries.empty()) return false;
        clear();
        previous_ = errors;
        for (const auto& error : errors) {
            StructuredDiagnostic issue;
            issue.source = "script.compile";
            issue.code = error.at("code").get<std::string>();
            issue.line = std::max(1u, error.value("line", 1u));
            issue.message = error.at("message").get<std::string>();
            if (issue.message.empty()) issue.message = issue.code;
            if (error.contains("column")) issue.message = "Column " + std::to_string(error.at("column").get<unsigned>())
                                                         + " - " + issue.message;
            issue.document = host.document;
            issue.path = error.value("path", std::string{});
            if (issue.path.empty()) issue.path = project.u8string();
            const auto relative = fs::u8path(issue.path).lexically_relative(root);
            if (!relative.empty() && !relative.is_absolute() && *relative.begin() != "..")
                issue.asset = "assets:/" + relative.generic_u8string();
            issue.id = "managed-build-" + std::to_string(++sequence_);
            active.record(issue);
            if (host.history) host.history->record(issue);
            RuntimeDiagnostics::instance().warning(issue.source, issue.path + "(" + std::to_string(issue.line)
                + "): " + issue.code + " " + issue.message);
            entries.push_back(std::move(issue));
        }
        return true;
    }

private:
    std::uint64_t sequence_ = 0;
    Json previous_;
};
} // namespace azurerender::managed_build
