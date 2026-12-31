#include "render/reload/ShaderInputs.hpp"

#include "assets/MaterialData.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "resources/BinaryFile.hpp"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <mutex>
#include <sstream>

namespace azurerender::reload {
struct ShaderInputCache {
    using Clock = std::chrono::steady_clock;
    Clock::time_point fullScan{};
    fs::path stagingParent;
    std::map<fs::path, fs::file_time_type> timestamps;
    std::mutex mutex;
    std::vector<fs::path> expired;

    // Leases may be returned from the frame thread after GPU completion.
    // Only the watcher worker (or final shutdown) removes the directory tree.
    void collect() {
        std::vector<fs::path> paths;
        {
            std::lock_guard lock(mutex);
            expired.swap(paths);
        }
        for (const auto& path : paths) {
            std::error_code error;
            fs::remove_all(path, error);
            if (error) RuntimeDiagnostics::instance().warning("shader.retire",
                path.u8string() + " [" + std::to_string(error.value()) + "] " + error.message());
        }
    }
    ~ShaderInputCache() { collect(); }
};
namespace {
using Json = nlohmann::json;
constexpr std::size_t MiB = 1024u * 1024u;

std::optional<std::string> text(const fs::path& path, std::size_t limit) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return {};
    const auto length = input.tellg();
    if (length < 0 || static_cast<std::uint64_t>(length) > limit)
        throw Problem(path, 1, "SourceSize", "Reload input exceeds its byte limit");
    std::string result(static_cast<std::size_t>(length), '\0');
    input.seekg(0);
    if (!input.read(result.data(), length) || input.peek() != std::char_traits<char>::eof() || input.bad())
        return {}; // a save in progress will be observed again before compilation
    return result;
}

bool contained(const fs::path& base, const fs::path& path) {
    const auto relative = path.lexically_relative(base);
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}

struct Sources {
    const fs::path& root;
    Snapshot snapshot;
    std::map<fs::path, std::vector<fs::path>> edges;
    std::size_t remaining = 64 * MiB;

    const auto& read(const fs::path& path) {
        auto [at, fresh] = snapshot.files.try_emplace(path);
        if (fresh) {
            if (snapshot.files.size() > 4096) throw Problem(path, 1, "SourceCount", "Too many reload inputs");
            at->second = text(path, std::min(remaining, 16 * MiB));
            if (at->second) remaining -= at->second->size();
        }
        return at->second;
    }
    void visit(const fs::path& path, std::set<fs::path>& visited, unsigned depth = 0) {
        if (!visited.insert(path).second) return;
        if (depth > 64) throw Problem(path, 1, "IncludeDepth", "Include nesting exceeds 64");
        auto [found, fresh] = edges.try_emplace(path);
        if (fresh) {
            const auto& contents = read(path);
            if (!contents) return;
            std::istringstream in(*contents);
            std::string line;
            while (std::getline(in, line)) {
                auto i = line.find_first_not_of(" \t");
                if (i == std::string::npos || line[i] != '#') continue;
                i = line.find_first_not_of(" \t", i + 1);
                if (i == std::string::npos || line.compare(i, 7, "include")) continue;
                i = line.find_first_not_of(" \t", i + 7);
                if (i == std::string::npos || (line[i] != '"' && line[i] != '<')) continue;
                const bool local = line[i] == '"';
                const auto end = line.find(local ? '"' : '>', i + 1);
                if (end == std::string::npos) continue;
                const auto next = includePath(root, path, line.substr(i + 1, end - i - 1), local);
                if (!next.empty()) found->second.push_back(next);
            }
        }
        for (const auto& child : found->second) visit(child, visited, depth + 1);
    }
};

struct Directory {
    std::shared_ptr<ShaderInputCache> cache;
    fs::path path;
    explicit Directory(std::shared_ptr<ShaderInputCache> owner) : cache(std::move(owner)) {
        static std::atomic<std::uint64_t> sequence{0};
        const auto& base = cache->stagingParent;
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned i = 0; i < 16; ++i) {
            auto name = base / ("azure-reload-" + std::to_string(now) + "-" + std::to_string(++sequence));
            if (fs::create_directory(name)) { path = std::move(name); return; }
        }
        throw std::runtime_error("Cannot reserve a private shader generation");
    }
    ~Directory() {
        try {
            std::lock_guard lock(cache->mutex);
            cache->expired.push_back(std::move(path));
        } catch (...) {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    }
};

unsigned changedLine(const std::optional<std::string>& previous, const std::optional<std::string>& next) {
    if (!previous || !next) return 1;
    const auto difference = std::mismatch(previous->begin(), previous->end(), next->begin(), next->end());
    return 1u + static_cast<unsigned>(std::count(next->begin(), difference.second, '\n'));
}

// With an unrelated edit earlier in the save, point at the changed GLSL
// declaration. The first differing line is the fallback for macros or removals.
unsigned changedLayout(const std::optional<std::string>& before, const std::optional<std::string>& after) {
    if (!before || !after) return 0;
    std::istringstream lines(*after);
    unsigned number = 0;
    for (std::string line; std::getline(lines, line);) {
        ++number;
        if (const auto comment = line.find("//"); comment != std::string::npos) line.erase(comment);
        const auto start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line.compare(start, 6, "layout")) continue;
        line.erase(line.find_last_not_of(" \t\r") + 1);
        if (before->find(line.substr(start)) == std::string::npos) return number;
    }
    return 0;
}

std::shared_ptr<const MaterialData> material(const fs::path& path, const std::optional<std::string>& input,
                                             const std::optional<std::string>& previous) {
    if (!input) throw Problem(path, 1, "MissingMaterial", "Cannot read material");
    try {
        return std::make_shared<MaterialData>(MaterialData::parse(Json::parse(*input)));
    } catch (const Json::parse_error& error) {
        const auto pos = std::min(input->size(), error.byte ? error.byte - 1 : 0);
        throw Problem(path, 1 + static_cast<unsigned>(std::count(input->begin(), input->begin() + pos, '\n')),
                      "MaterialSyntax", error.what());
    } catch (const std::exception& error) {
        throw Problem(path, changedLine(previous, input), "MaterialSchema", error.what());
    }
}
} // namespace

Problem::Problem(const fs::path& path, unsigned line, const std::string& code, const std::string& message)
    : std::runtime_error(message) {
    entry.source = path.extension() == ".azurematerial" ? "material.reload" : "shader.compile";
    entry.code = code;
    entry.message = message;
    entry.path = path.u8string();
    entry.line = line;
}

fs::path includePath(const fs::path& root, const fs::path& parent, const std::string& name,
                     bool relative, const Files* files) {
    const auto include = fs::u8path(name);
    if (include.has_root_path()) return {};
    const auto local = (parent.parent_path() / include).lexically_normal();
    const auto exists = [&](const fs::path& file) {
        return files ? files->count(file) && files->at(file).has_value() : fs::is_regular_file(file);
    };
    auto path = relative && contained(root, local) && exists(local) ? local : (root / include).lexically_normal();
    if (!contained(root, path) || (!files && !contained(root, fs::weakly_canonical(path)))) return {};
    return path;
}

ShaderInputs::ShaderInputs(const RenderReloadSettings& options)
    : cache_(std::make_shared<ShaderInputCache>()), binary_(options.binaryRoot),
      entireCatalog_(options.outputs.empty() || options.retainAllBinaries) {
    cache_->stagingParent = options.stagingParent.empty() ? fs::temp_directory_path()
                                                         : fs::canonical(options.stagingParent);
    for (const auto& path : options.materials) {
        if (path.extension() != ".azurematerial") throw std::invalid_argument("Expected .azurematerial input");
        materials_.push_back(fs::absolute(path).lexically_normal());
    }
    if (options.catalog.empty()) return;
    auto config = text(options.catalog, 4 * MiB);
    if (!config) throw Problem(options.catalog, 1, "Catalog", "Missing shader reload catalog");
    const auto json = Json::parse(*config);
    const auto& list = json.at("programs");
    if (json.at("schemaVersion") != 2 || !list.is_array() || list.empty() || list.size() > 1024)
        throw Problem(options.catalog, 1, "Catalog", "Invalid version 2 shader program catalog");
    source_ = fs::canonical(fs::u8path(json.at("sourceRoot").get<std::string>()));
    const auto binaries = fs::canonical(fs::u8path(json.at("binaryRoot").get<std::string>()));
    if (!binary_.empty() && !fs::equivalent(binaries, binary_))
        throw Problem(options.catalog, 1, "Catalog", "Catalog does not describe this render device's shaders");
    binary_ = binaries;
    std::set<std::string> wanted(options.outputs.begin(), options.outputs.end()), seen;
    for (const auto& row : list) {
        Program program;
        program.output = row.at("output").get<std::string>();
        if (!options.outputPrefixes.empty() &&
            std::none_of(options.outputPrefixes.begin(), options.outputPrefixes.end(),
                         [&](const auto& prefix) { return program.output.rfind(prefix, 0) == 0; })) continue;
        if (!options.outputs.empty() && !wanted.count(program.output)) continue;
        const auto output = fs::u8path(program.output);
        if (output.filename() != output || output.extension() != ".spv" || !seen.insert(program.output).second)
            throw Problem(options.catalog, 1, "Catalog", "Invalid or duplicate shader output");
        program.source = (source_ / fs::u8path(row.at("source").get<std::string>())).lexically_normal();
        const auto ext = program.source.extension();
        if (ext != ".glsl" && ext != ".frag" && ext != ".vert" && ext != ".comp") continue;
        if (!contained(source_, fs::weakly_canonical(program.source)))
            throw Problem(options.catalog, 1, "Catalog", "Shader source is outside the source root");
        program.defines = row.value("defines", std::vector<std::string>{});
        for (const auto& value : row.value("arguments", std::vector<std::string>{})) {
            if (value == "--target-env=vulkan1.1") program.vulkan = 11;
            else if (value == "--target-env=vulkan1.3") program.vulkan = 13;
            else throw Problem(options.catalog, 1, "Catalog", "Unsupported GLSL argument " + value);
        }
        wanted.erase(program.output);
        programs_.push_back(std::move(program));
    }
    if (!wanted.empty()) throw Problem(options.catalog, 1, "Catalog", "Missing program " + *wanted.begin());
}

bool ShaderInputs::needsRead() const {
    cache_->collect();
    // Full rereads cover same-timestamp edits and a newly shadowed include.
    if (ShaderInputCache::Clock::now() >= cache_->fullScan) return true;
    std::error_code error;
    for (const auto& [path, previous] : cache_->timestamps)
        if (fs::last_write_time(path, error) != previous) return true;
    return false;
}

Snapshot ShaderInputs::read() const {
    cache_->collect();
    Sources sources{source_};
    for (const auto& program : programs_)
        sources.visit(program.source, sources.snapshot.dependencies[program.output]);
    for (const auto& path : materials_) sources.read(path);
    cache_->timestamps.clear();
    std::error_code error;
    for (const auto& file : sources.snapshot.files)
        cache_->timestamps.emplace(file.first, fs::last_write_time(file.first, error));
    cache_->fullScan = ShaderInputCache::Clock::now() + std::chrono::seconds(1);
    return std::move(sources.snapshot);
}

RenderReloadBatch ShaderInputs::build(const Snapshot& current, const Snapshot& active, const RenderReloadBatch& base,
                                      std::atomic<bool>& cancel, std::uint64_t& compiled) const {
    // Keep all borrowed inputs on the worker stack during validation. Only a
    // successful material-only edit needs to acquire the previous program lease.
    decltype(RenderReloadBatch::materials) materials;
    std::vector<std::string> programs;
    const auto previous = [&](const auto& path) -> const std::optional<std::string>& {
        static const std::optional<std::string> absent;
        const auto it = active.files.find(path);
        return it == active.files.end() ? absent : it->second;
    };
    for (const auto& path : materials_) {
        const auto& input = current.files.at(path);
        if (input != previous(path)) materials[path] = material(path, input, previous(path));
    }
    std::map<std::string, std::vector<char>> changed;
    for (const auto& program : programs_) {
        if (cancel.load()) throw std::runtime_error("Shader reload cancelled");
        const auto& paths = current.dependencies.at(program.output);
        const auto edit = std::find_if(paths.begin(), paths.end(), [&](const auto& path) {
            return previous(path) != current.files.at(path);
        });
        if (edit == paths.end() && paths == active.dependencies.at(program.output)) continue;
        ++compiled;
        auto code = compile(program, source_, current.files);
        const auto baseline = readBinaryFile((binary_ / fs::u8path(program.output)).u8string());
        if (!sameInterface(baseline, code)) {
            auto path = edit == paths.end() ? program.source : *edit;
            auto line = changedLine(previous(path), current.files.at(path));
            for (const auto& file : paths) {
                const auto& content = current.files.at(file);
                if (previous(file) == content) continue;
                if (const auto location = changedLayout(previous(file), content)) {
                    path = file;
                    line = location;
                    break;
                }
            }
            throw Problem(path, line, "ShaderInterface", "Incompatible stage I/O, descriptor, push constant or "
                          "specialization layout in " + program.output);
        }
        changed.emplace(program.output, std::move(code));
        programs.push_back(program.output);
    }
    const auto& directory = base.directory.empty() ? binary_ : base.directory;
    if (changed.empty())
        return {directory, base.directoryLease, {}, std::move(materials), base.generation + 1};
    const auto staging = std::make_shared<Directory>(cache_);
    // Link only immutable, unchanged inputs. Edited outputs are always new files.
    const auto copy = [&](const fs::path& input) {
        const auto name = input.filename();
        if (name.extension() != ".spv" || changed.count(name.u8string())) return;
        const auto output = staging->path / name;
        std::error_code error;
        fs::create_hard_link(input, output, error);
        if (error) fs::copy_file(input, output);
    };
    if (entireCatalog_) {
        for (const auto& entry : fs::directory_iterator(directory)) copy(entry.path());
    } else {
        for (const auto& program : programs_) copy(directory / fs::u8path(program.output));
    }
    for (const auto& [name, bytes] : changed) {
        const auto path = staging->path / fs::u8path(name);
        if (fs::exists(path)) throw std::runtime_error("Shader output name collision: " + name);
        std::ofstream output(path, std::ios::binary);
        output.write(bytes.data(), bytes.size());
        output.close();
        if (!output) throw std::runtime_error("Cannot stage " + name);
    }
    return {staging->path, staging, std::move(programs), std::move(materials), base.generation + 1};
}
} // namespace azurerender::reload
