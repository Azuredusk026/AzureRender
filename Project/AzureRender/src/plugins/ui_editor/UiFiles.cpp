#include "UiFiles.hpp"
#include "runtime/Project.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace azurerender::ui_editor {
namespace fs = std::filesystem;
namespace {
const char* initialRml = R"(<rml>
<head>
    <title>HUD</title>
    <style>
        body { display: block; margin: 0; width: 100%; height: 100%; font-family: AzureGame; font-size: 20px; color: #ffffff; }
    </style>
</head>
<body>
</body>
</rml>
)";
std::string relativeTo(const std::string& doc, const std::string& href) {
    const auto path = fs::u8path(href);
    if (path.has_root_path() || href.find(':') != std::string::npos)
        throw std::invalid_argument("Expected a project-relative stylesheet");
    return doc.substr(0, doc.find_last_of('/') + 1) + href;
}

struct Write {
    fs::path path, pending, recovery;
    const std::string* before;
    const std::string& after;
    bool published = false;

    void verify() const {
        if (before ? readSource(path) != *before : fs::exists(fs::symlink_status(path)))
            throw std::runtime_error("UI file changed on disk: " + path.u8string());
    }
    void rollback() const {
        if (readSource(path) != after) throw std::runtime_error("Concurrent save");
        if (before) fs::rename(recovery, path);
        else fs::remove(path);
    }
};
void write(const fs::path& path, const std::string& bytes) {
    std::ofstream stream;
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.open(path, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
}
} // namespace

std::string readSource(const fs::path& path) {
    if (!fs::is_regular_file(fs::symlink_status(path)) || fs::file_size(path) > (8u << 20))
        throw std::runtime_error("Missing or oversized UI file: " + path.u8string());
    std::ifstream input(path, std::ios::binary);
    std::string contents(static_cast<std::size_t>(fs::file_size(path)), '\0');
    if (!input.read(contents.data(), static_cast<std::streamsize>(contents.size())) ||
        input.peek() != std::char_traits<char>::eof() || input.bad())
        throw std::runtime_error("Cannot read stable UI file: " + path.u8string());
    return contents;
}

fs::path projectFile(const Project& project, const std::string& reference, const char* extension) {
    if (!project.mounts.count(reference.substr(0, reference.find(":/"))) ||
        reference.find_first_of("\\\0", 0, 2) != std::string::npos)
        throw std::invalid_argument("Expected a project mount path");
    auto path = project.resolve(reference);
    auto actual = path.extension().u8string();
    std::string expected(extension);
    const auto lower = [](unsigned char ch) { return char(std::tolower(ch)); };
    std::transform(actual.begin(), actual.end(), actual.begin(), lower);
    std::transform(expected.begin(), expected.end(), expected.begin(), lower);
    if (actual != expected) throw std::invalid_argument("Expected " + std::string(extension));
    return path;
}

Sources UiFiles::load(const Project& project, const std::string& name, bool create) {
    reference = name;
    path = projectFile(project, reference, ".rml");
    if (create) {
        if (fs::exists(fs::symlink_status(path)) || !fs::is_directory(path.parent_path()))
            throw std::invalid_argument("Choose an unused .rml name in an existing project folder");
        return {initialRml, {}};
    }
    UiDocumentModel document({readSource(path), {}});
    auto data = document.sources();
    for (auto key : document.links()) {
        const auto href = document.at(key).get("href");
        if (sheets.count(href)) continue;
        const auto file = projectFile(project, relativeTo(reference, href), ".rcss");
        for (const auto& other : sheets)
            if (fs::equivalent(file, other.second)) throw std::invalid_argument("Ambiguous stylesheet alias");
        if (sheets.size() >= 64) throw std::invalid_argument("Too many stylesheets");
        sheets.emplace(href, file);
        data.sheets.emplace(href, readSource(file));
    }
    return data;
}

void UiFiles::save(const Project& project, const Sources* previous, const Sources& next) const {
    std::vector<Write> files;
    const auto add = [&](const std::string& name, const fs::path& expected,
                         const std::string* before, const std::string& after) {
        if (projectFile(project, name, expected.extension().u8string().c_str()) != expected)
            throw std::runtime_error("UI mount changed: " + name);
        const auto unique = [&] { return expected.parent_path() / (".ui-" + newDocumentIdentity() + ".tmp"); };
        files.push_back({expected, unique(), unique(), before, after});
    };
    for (const auto& [href, file] : sheets)
        add(relativeTo(reference, href), file, &previous->sheets.at(href), next.sheets.at(href));
    add(reference, path, previous ? &previous->rml : nullptr, next.rml);

    const auto clean = [&] {
        std::error_code ignored;
        for (const auto& file : files) {
            fs::remove(file.pending, ignored);
            fs::remove(file.recovery, ignored);
        }
    };
    try {
        for (const auto& file : files) {
            file.verify();
            if (file.before && file.after == *file.before) continue;
            write(file.pending, file.after);
            if (file.before) write(file.recovery, *file.before);
        }
        for (auto& file : files) {
            file.verify();
            if (file.before && file.after == *file.before) continue;
            if (file.before) fs::rename(file.pending, file.path);
            else fs::copy_file(file.pending, file.path, fs::copy_options::none);
            file.published = true;
        }
        for (const auto& file : files)
            if (readSource(file.path) != file.after) throw std::runtime_error("UI save verification failed");
    } catch (...) {
        std::string recovery;
        for (auto it = files.rbegin(); it != files.rend(); ++it) if (it->published) {
            try { it->rollback(); } catch (...) { recovery += " " + it->recovery.u8string(); }
        }
        if (!recovery.empty()) throw std::runtime_error("UI rollback conflict. Retained copies:" + recovery);
        clean();
        throw;
    }
    clean();
}
} // namespace azurerender::ui_editor
