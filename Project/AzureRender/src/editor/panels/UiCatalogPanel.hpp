#pragma once
#include <functional>
#include <string>
namespace azurerender {
void drawUiCatalog(bool* open, const std::function<void(const std::string&)>& observe);
}
