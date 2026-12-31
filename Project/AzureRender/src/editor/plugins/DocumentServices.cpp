#include "DocumentServices.hpp"
#include <algorithm>

namespace azurerender {
bool DocumentServices::dirty() const {
    for (const auto& [key, entry] : instances_)
        if (entry.document && entry.document->dirty()) return true;
    return false;
}

std::vector<std::string> DocumentServices::dirtyPackages() const {
    std::vector<std::string> result;
    for (const auto& [key, entry] : instances_)
        if (entry.document && entry.document->dirty()) result.push_back(entry.package);
    std::sort(result.begin(),result.end());
    return result;
}

void DocumentServices::saveDirty() {
    for (const auto& [key, entry] : instances_) {
        if (!entry.document || !entry.document->dirty()) continue;
        try {
            entry.document->save();
            if (entry.document->dirty()) throw std::runtime_error("文档仍有未保存的修改。");
        } catch (const std::exception& error) {
            throw std::runtime_error(entry.package+" 保存失败，"+error.what());
        }
    }
}
} // namespace azurerender
