#pragma once

#include "narrative/NarrativeProgram.hpp"
#include <filesystem>

namespace azurerender {
class AssetDatabase;
struct AssetRecord;
namespace story {
inline constexpr auto assetExtension = ".story.azluadata";
std::shared_ptr<const std::string> readStoryBytes(const std::filesystem::path&, std::size_t limit,
                                               const std::shared_ptr<const std::string>& previous = {});
bool isStoryPath(const std::string& path);
const AssetRecord& storyRecord(const AssetDatabase&, const std::string& reference);
narrative::NarrativeProgram::Catalog assetCommands();

// Editor layout is optional. Only the v2 graph reaches the compiler.
nlohmann::json unpackAsset(nlohmann::json value, nlohmann::json* positions = nullptr);
std::shared_ptr<const narrative::NarrativeProgram> compileAsset(const nlohmann::json&);
std::shared_ptr<const narrative::NarrativeProgram> loadAsset(const AssetDatabase&, const std::string& reference);
} // namespace story
} // namespace azurerender
