#pragma once

#include "runtime/Project.hpp"
#include "scripting/dotnet/ManagedBuildCoordinator.hpp"

#include <fstream>
#include <iostream>
#include <thread>

namespace managed_tests {
using namespace azurerender;
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

inline void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

inline std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(bool(input), "Missing test file");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

inline void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream << text;
    stream.close();
    require(bool(stream), "Cannot write test file");
}

struct Fixture {
    const fs::path root = fs::temp_directory_path() /
        ("azure-incremental-" + std::to_string(Clock::now().time_since_epoch().count()));
    const fs::path projectFile = root / "project.azureproject";
    const fs::path source = root / "assets/Live.cs";
    const fs::path manifest = root / "assets/Live.azscript";
    const fs::path assembly = root / "assets/compiled/ProjectScripts.dll";
    ManagedBuildOptions options;

    Fixture(int argc, char** argv) {
        require(argc == 3, "Expected CoreCLR directory and development compiler");
        Project::create(root, "Live build");
        auto project = Json::parse(read(projectFile));
        const auto engine = root / "assets/engine";
        fs::create_directories(engine);
        for (const auto* name : {"Azure.Engine.dll", "Azure.Engine.runtimeconfig.json", "Azure.Engine.deps.json"})
            fs::copy_file(fs::path(argv[1]) / name, engine / name);
        project["scripting"] = {{"schemaVersion", 1}, {"backend", "coreclr"},
            {"module", "assets:/engine/Azure.Engine.dll"}, {"runtimeConfig", "assets:/engine/Azure.Engine.runtimeconfig.json"}};
        write(projectFile, project.dump(2));
        options.compiler = fs::absolute(argv[2]);
        options.enabled = true;
        options.scanInterval = 7ms;
        options.debounce = 34ms;
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    void edit(const std::string& value) const {
        write(source, "using Azure.Engine;\nnamespace ProjectScripts;\n"
            "public sealed class Live : ScriptBehaviour {\n"
            "    public override void Update(double delta) {\n"
            "        int x = " + value + ";\n"
            "        Self.Set(\"azure.transform\", \"translation\", new System.Text.Json.Nodes.JsonArray(x, 2, 3));\n"
            "    }\n}\n");
    }
};

template<class Pump, class Condition>
void until(const ManagedBuildCoordinator& builds, Pump pump, Condition satisfied, const char* step) {
    const auto until = Clock::now() + 15s;
    while (!satisfied()) {
        pump();
        if (Clock::now() >= until) {
            const auto& status = builds.status();
            std::cerr << "builds=" << status.builds << " published=" << status.published
                      << " rejected=" << status.rejected << " discarded=" << status.discarded
                      << " issues=" << builds.diagnostics().query().dump() << '\n';
            throw std::runtime_error(step);
        }
        std::this_thread::sleep_for(2ms);
    }
}

template<class Pump>
void pumpFor(Pump pump, std::chrono::milliseconds duration = 100ms) {
    const auto until = Clock::now() + duration;
    do {
        pump();
        std::this_thread::sleep_for(2ms);
    } while (Clock::now() < until);
}
} // namespace managed_tests
