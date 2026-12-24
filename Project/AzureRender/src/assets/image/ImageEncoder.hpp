#pragma once
#include "assets/AssetTransfer.hpp"
namespace azurerender {
AssetTransferReport prepareImageExport(const AssetTransferRequest& request,const AssetCancellation& cancelled);
AssetTransferReport planImageExport(const AssetTransferRequest& request,const AssetCancellation& cancelled);
nlohmann::json normalizeImageExportSettings(const std::string& format,const nlohmann::json& settings);
enum class PngCompression { Default, Store };
void writeRgba8Png(const std::filesystem::path& target,unsigned width,unsigned height,const unsigned char* pixels,
                   PngCompression compression=PngCompression::Default);
}
