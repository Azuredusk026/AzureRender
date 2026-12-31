#pragma once

#include "render/reload/RenderReloadService.hpp"

#include <fstream>
#include <iostream>
#include <set>
#include <thread>

namespace reload_test {
using namespace azurerender;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
inline std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(input.good(), "Cannot read " + path.u8string());
    return {std::istreambuf_iterator<char>(input), {}};
}
inline void save(const fs::path& path, const std::string& source) {
    std::ofstream output(path, std::ios::binary);
    output << source;
    output.close();
    require(output.good(), "Cannot save " + path.u8string());
}
inline std::string replace(std::string source, const std::string& from, const std::string& to) {
    const auto at = source.find(from);
    require(at != std::string::npos, "Missing shader fixture token " + from);
    source.replace(at, from.size(), to);
    return source;
}

struct Workspace {
    fs::path root, sources, binaries;
    RenderReloadSettings options;
    Workspace(const fs::path& catalog, std::set<std::string> outputs) {
        auto config = Json::parse(read(catalog));
        auto selected = Json::array();
        const auto original = fs::u8path(config.at("sourceRoot").get<std::string>());
        binaries = fs::u8path(config.at("binaryRoot").get<std::string>());
        root = fs::temp_directory_path() / ("azure-render-edit-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(root), "Could not create isolated workspace");
        sources = root / "source";
        fs::create_directory(sources);
        for (const auto& program : config.at("programs")) {
            if (!outputs.erase(program.at("output").get<std::string>())) continue;
            selected.push_back(program);
            const auto name = fs::u8path(program.at("source").get<std::string>());
            fs::create_directories((sources / name).parent_path());
            fs::copy_file(original / name, sources / name, fs::copy_options::skip_existing);
        }
        require(outputs.empty(), "Missing program in build catalog");
        for (const auto& file : fs::recursive_directory_iterator(original)) {
            if (file.path().extension() != ".glsl") continue;
            const auto path = sources / file.path().lexically_relative(original);
            fs::create_directories(path.parent_path());
            fs::copy_file(file.path(), path, fs::copy_options::skip_existing);
        }
        config["programs"] = std::move(selected);
        config["sourceRoot"] = sources.u8string();
        options.binaryRoot = binaries;
        options.stagingParent = root / "generations";
        fs::create_directory(options.stagingParent);
        options.catalog = root / "shader-reload.json";
        options.pollInterval = 4ms;
        options.debounce = 35ms;
        save(options.catalog, config.dump());
    }
    void checkRetirement() const {
        require(fs::is_empty(options.stagingParent), "A live shader directory survived shutdown");
    }
    ~Workspace() { std::error_code ec; fs::remove_all(root, ec); }
};
} // namespace reload_test
