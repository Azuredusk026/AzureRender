#include "plugins/unity_import/UnityImportJob.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include <fstream>
#include <iostream>
#include <thread>

using namespace azurerender::unity_import;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* detail) {
    if (!ok) throw std::runtime_error(detail);
}
void wait(ImportJob& job) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!job.ready()) {
        check(std::chrono::steady_clock::now() < deadline, "Worker timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
void exercise(const fs::path& root) {
    const auto source = fs::absolute("tests/importers/unity/fixture");
    const auto target = root / "export";
    const Json options{{"scene","Assets/Gallery.unity"},{"target",target.u8string()},{"strict",true}};
    auto inside = options;
    inside["target"] = (source / "Assets" / "invalid").u8string();
    bool refused = false;
    try { ImportJob job(source, inside); } catch (const std::invalid_argument&) { refused = true; }
    check(refused, "Output in source accepted");
    {
        ImportJob job(source, options);
        wait(job);
        check(!fs::exists(target) && job.progress() >= .96F, "Child published too early");
        job.cancel();
        check(job.finish().is_null(), "Late cancellation committed");
    }
    check(fs::is_empty(root), "Cancellation leaked a candidate directory");
    {
        ImportJob job(source, options);
        wait(job);
        fs::create_directory(target);
        std::ofstream(target / "keep") << "local";
        bool rejected = false;
        try { job.finish(); } catch (const std::exception&) { rejected = true; }
        check(rejected && fs::is_regular_file(target/"keep") && !fs::exists(target/"project.azureproject"),
              "A competing destination was overwritten");
    }
    {
        auto fail = options;
        fail["target"] = (root / "bad").u8string();
        fail["scene"] = "Assets/missing.unity";
        ImportJob job(source, fail);
        wait(job);
        bool diagnosed = false;
        try { job.finish(); } catch (const std::exception&) { diagnosed = !job.log().empty(); }
        check(diagnosed && !fs::exists(root/"bad"), "Failed compiler lost diagnostic or left output");
    }
    {
        auto pending = options;
        pending["target"] = (root / "pending").u8string();
        ImportJob job(source, pending);
    }
    for (const auto& file : fs::directory_iterator(root))
        check(file.path() == target, "Plugin teardown leaked staging files");
}
}
int main() try {
    const auto root = fs::temp_directory_path() / ("unity-plugin-" + azurerender::newDocumentIdentity());
    check(fs::create_directory(root), "Temporary directory conflict");
    exercise(root);
    fs::remove_all(root);
    std::cout << "Unity publication, late cancellation, subprocess errors and teardown passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
