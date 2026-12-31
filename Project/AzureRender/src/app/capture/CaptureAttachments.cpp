#include "app/capture/CaptureState.hpp"
#include "extensions/ISceneRenderer.hpp"

#include <fstream>
#include <iomanip>
#include <stdexcept>

namespace azurerender::capture {
namespace {
template <class T>
void writePlane(const std::filesystem::path& path, const std::vector<T>& data) {
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(T)));
    output.close();
    if (!output) throw std::runtime_error("Failed to write scene reference attachment: " + path.u8string());
}

void appendDepth(std::ostream& out, const std::filesystem::path& directory, const SceneReferenceDepthCapture& depth) {
    // Check all planes before writing the first one. In particular, an ID mask
    // without its normal plane cannot be replayed on a later frame.
    const auto pixels = std::size_t(depth.extent.width) * depth.extent.height;
    if (!pixels || depth.rasterDepth.size() != pixels || depth.hardwareDepth.size() != pixels)
        throw std::runtime_error("Invalid scene reference depth capture dimensions");
    const bool visibility = !depth.packedNormals.empty() || !depth.objectIds.empty();
    if (visibility && (depth.packedNormals.size() != pixels || depth.objectIds.size() != pixels))
        throw std::runtime_error("Invalid scene reference visibility input dimensions");
    if (!depth.objectVisibility.empty() && (!visibility || depth.objectVisibility.size() != pixels))
        throw std::runtime_error("Invalid scene reference object visibility dimensions");

    constexpr auto raster = "reference-depth-r32.bin";
    constexpr auto hardware = "reference-depth-d32.bin";
    writePlane(directory / raster, depth.rasterDepth);
    writePlane(directory / hardware, depth.hardwareDepth);
    out << "  \"referenceSceneDepth\": {\"width\": " << depth.extent.width
        << ", \"height\": " << depth.extent.height << ", \"submission\": " << depth.submission
        << ", \"rowOrigin\": \"bottom-left\""
        << ", \"raster\": " << std::quoted(raster) << ", \"hardware\": " << std::quoted(hardware);
    if (visibility) {
        constexpr auto normals = "reference-normals-a2b10g10r10.bin";
        constexpr auto ids = "reference-object-ids-r8.bin";
        writePlane(directory / normals, depth.packedNormals);
        writePlane(directory / ids, depth.objectIds);
        out << ", \"normalFrame\": \"reference\", \"packedNormals\": " << std::quoted(normals)
            << ", \"objectIds\": " << std::quoted(ids);
    }
    if (!depth.objectVisibility.empty()) {
        constexpr auto mask = "reference-object-visibility-rg8.bin";
        writePlane(directory / mask, depth.objectVisibility);
        out << ", \"objectVisibility\": " << std::quoted(mask);
    }
    out << "},\n";
}
} // namespace

void appendCaptureAttachments(std::ostream& out, const std::filesystem::path& directory,
                              const ISceneRenderer* scene) {
    if (!scene) {
        out << "  \"animationIndex\": 0,\n  \"animation\": \"\",\n";
        return;
    }
    if (const auto depth = scene->readReferenceSceneDepth()) appendDepth(out, directory, *depth);
    scene->appendCaptureManifestFields(out);
}
} // namespace azurerender::capture
