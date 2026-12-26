#include "editor/workbench/WorkbenchPresetFiles.hpp"

#include "editor/EditorContext.hpp"
#include "editor/commands/EditContracts.hpp"
#include "foundation/FileLock.hpp"
#include "foundation/NativeFilePath.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace azurerender {
namespace {
namespace fs = std::filesystem;
using Bytes = WorkbenchPresetFiles::Bytes;

fs::path targetPath(const EditorContext& context, const std::string& basename) {
    if (basename.size() <= 5 || basename.size() > 96 ||
        basename.compare(basename.size() - 5, 5, ".json") != 0 ||
        !std::all_of(basename.begin(), basename.end() - 5, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '-' || c == '_';
        }))
        throw EditRejection("Invalid preset filename");
    const auto& source = context.isProject() ? context.project().file : context.scenePath();
    if (source.empty()) throw EditRejection("Save the document before using preset files");
    const auto root = nativeFilePath(fs::canonical(fs::absolute(source).parent_path()));
    const auto directory = root / "config";
    // Check junctions as well as symlinks, including dangling links.
    if (fs::is_symlink(directory) || nativeFilePath(fs::weakly_canonical(directory)) != directory)
        throw EditRejection("Preset directory must be local to the project");
    const auto file = directory / basename;
    if (fs::is_symlink(file) || (fs::exists(file) &&
        (!fs::is_regular_file(file) || fs::hard_link_count(file) != 1 ||
         nativeFilePath(fs::weakly_canonical(file)) != file)))
        throw EditRejection("Preset file must be a local regular file");
    return file;
}

Bytes readBytes(const fs::path& file) {
    if (!fs::exists(file)) return {};
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::streamoff>(input.tellg());
    if (size < 0 || size > static_cast<std::streamoff>(WorkbenchPresetFiles::maxBytes))
        throw EditRejection("Cannot read preset file or file exceeds 256 KiB");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(bytes.data(), static_cast<std::streamsize>(size)) ||
        input.peek() != std::char_traits<char>::eof())
        throw EditRejection("Preset file changed while reading");
    return bytes;
}
}  // namespace

WorkbenchPresetFiles::Bytes WorkbenchPresetFiles::read(const EditorContext& context,
                                                       const std::string& basename) {
    try {
        return readBytes(targetPath(context, basename));
    } catch (const std::system_error& e) {
        throw EditRejection(std::string("Cannot open preset file: ") + e.what());
    }
}

void WorkbenchPresetFiles::replace(const EditorContext& context, const std::string& basename,
                                   const Bytes& expected, const Bytes& desired) {
    if (desired && (desired->empty() || desired->size() > maxBytes))
        throw EditRejection("Preset file must contain 1 to 262144 bytes");
    try {
        const auto file = targetPath(context, basename);
        const auto directory = file.parent_path();
        fs::create_directory(directory);
        const FileLock lock(directory / ".workbench-presets.lock", std::chrono::milliseconds(150));
        const auto verify = [&] {
            if (targetPath(context, basename) != file || readBytes(file) != expected)
                throw EditRejection("Preset file changed outside this edit: " + basename);
        };
        verify();
        if (expected == desired) return;
        if (!desired) {
            if (!fs::remove(file)) throw EditRejection("Preset file was removed outside this edit");
            return;
        }
        const auto staging = directory / (".workbench-" + newDocumentIdentity());
        const auto payload = staging / "payload.json";
        if (!fs::create_directory(staging)) throw EditRejection("Cannot reserve preset staging directory");
        std::error_code ignored;
        try {
            std::ofstream output(payload, std::ios::binary);
            output.exceptions(std::ios::failbit | std::ios::badbit);
            output.write(desired->data(), static_cast<std::streamsize>(desired->size()));
            output.close();
            verify();
            fs::rename(payload, file);
        } catch (...) {
            fs::remove(payload, ignored);
            fs::remove(staging, ignored);
            throw;
        }
        fs::remove(staging, ignored);
    } catch (const EditRejection&) {
        throw;
    } catch (const std::exception& e) {
        throw EditRejection(std::string("Cannot update preset file: ") + e.what());
    }
}
}  // namespace azurerender
