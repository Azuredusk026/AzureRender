#pragma once
#include <map>
#include <memory>
#include <string>
namespace azurerender {
struct MaterialData;
struct MaterialBinding {
    std::string path,fingerprint;
    std::map<std::string,std::string> textures;
    // A live generation consumes the same immutable document it validated.
    std::shared_ptr<const MaterialData> snapshot;
};
}
