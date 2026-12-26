#include "app/RenderGraphReport.hpp"
#include "foundation/NativeFilePath.hpp"
#include "render/RenderGraphJson.hpp"

#include <nlohmann/json.hpp>
#include <cstdio>
#include <stdexcept>

namespace azurerender {
void writeRenderGraphReport(const std::filesystem::path& destination, const RenderGraphSnapshot& graph,
                            std::uint64_t submission) {
    const auto text = describeRenderGraph(graph, submission).dump(2) + '\n';
    const auto path = nativeFilePath(destination);
#ifdef _WIN32
    auto* file = _wfopen(path.c_str(), L"wbx");
#else
    auto* file = std::fopen(path.c_str(), "wbx");
#endif
    if (!file) throw std::runtime_error("Cannot create a new graph report at " + destination.u8string());
    const auto written = std::fwrite(text.data(), 1, text.size(), file);
    if (std::fclose(file) != 0 || written != text.size())
        throw std::runtime_error("Incomplete graph report at " + destination.u8string());
}

} // namespace azurerender
