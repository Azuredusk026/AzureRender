#pragma once
#include "UiDocumentModel.hpp"

namespace azurerender::ui_editor::rcss {
void validate(const std::string& source);
void validateChanges(const Fields& fields);
Fields declarations(const std::string& source);
Fields rule(const std::string& source, const std::string& selector);
std::string patch(const std::string& source, const Fields& fields);
std::string patchRule(const std::string& source, const std::string& selector, const Fields& fields);
} // namespace azurerender::ui_editor::rcss
