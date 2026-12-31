#pragma once
#include "UiDocumentModel.hpp"
#include <filesystem>

namespace azurerender {
class Project;
namespace ui_editor {

struct UiFiles {
    std::string reference;
    std::filesystem::path path;
    std::map<std::string, std::filesystem::path> sheets;

    Sources load(const Project&, const std::string& name, bool create);
    void save(const Project&, const Sources* previous, const Sources& next) const;
};

std::string readSource(const std::filesystem::path& path);
std::filesystem::path projectFile(const Project&, const std::string& reference, const char* extension);
} // namespace ui_editor
} // namespace azurerender
