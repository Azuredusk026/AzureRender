#include "runtime/AssetDatabase.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

using namespace azurerender;
namespace fs = std::filesystem;

namespace {
// The managed workspace and Windows file indexer can briefly hold a scan handle.
// Keep the real directory rename and fail if access stays denied.
void moveProject(const fs::path& source, const fs::path& destination) {
    for (int attempt = 0; ; ++attempt) {
        std::error_code error;
        fs::rename(source, destination, error);
        if (!error) return;
        if (error != std::errc::permission_denied || attempt == 20)
            throw fs::filesystem_error("Move test project", source, destination, error);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}
} // namespace

int main() {
    const auto temp = fs::temp_directory_path() / ("azure-2d-dependencies-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto root = temp / "original";
    const auto moved = temp / std::filesystem::u8path(u8"迁移后");
    try {
        fs::create_directory(temp);
        Project::create(root, "2D dependencies");
        for (const auto* name : {"image.svg", "normal.svg", "mask.svg", "alt.svg", "rule.svg"})
            std::ofstream(root / "assets" / name) << R"(<svg width="1" height="1"/>)";
        std::ofstream(root / "assets/dialog.rml") << "<rml><body></body></rml>";
        std::ofstream(root / "assets/layers.azure2d") << R"({
            "schemaVersion":2,"size":[640,360],"ui":"dialog.rml","rules":["rule.svg"],
            "items":[{"id":"plate","kind":"sprite","rect":[0,0,640,360],"image":"image.svg",
                      "mask":"mask.svg","normal":"normal.svg","variants":["alt.svg"]}]})";
        std::ofstream(root / "assets/scene.azure2d") << R"({
            "schemaVersion":1,"size":[640,360],
            "items":[{"id":"sprite","kind":"sprite","rect":[0,0,32,32],"image":"image.svg"}]})";
        std::string scene, layers;
        {
            AssetDatabase db(Project::load(root / "project.azureproject"));
            db.refresh();
            scene = db.idForPath("assets:/scene.azure2d");
            layers = db.idForPath("assets:/layers.azure2d");
            const auto image = db.idForPath("assets:/image.svg");
            if (db.records().at(scene).dependencies != std::vector<std::string>{image})
                throw std::runtime_error("2D image must be an asset dependency");
            const auto fingerprint = db.records().at(scene).fingerprint;
            if (db.records().at(layers).dependencies.size() != 6)
                throw std::runtime_error("Missing layered dependencies");
            for (const auto* name : {"normal.svg", "rule.svg"}) {
                const auto before = db.records().at(layers).fingerprint;
                std::ofstream(root / "assets" / name) << R"(<svg width="2" height="2"/>)";
                db.refresh(true);
                if (db.records().at(layers).fingerprint == before || db.records().at(scene).fingerprint != fingerprint)
                    throw std::runtime_error("Only consumers of the edited resource should be invalidated");
            }
            std::ofstream(root / "assets/image.svg") << R"(<svg width="2" height="2"/>)";
            db.refresh(true);
            if (db.records().at(scene).fingerprint == fingerprint)
                throw std::runtime_error("Image changes must invalidate the scene");
            db.writePack(root / "pack");
        }
        moveProject(root, moved);
        const auto path = AssetDatabase::resolvePack(moved / "pack", scene);
        const auto layerPath = AssetDatabase::resolvePack(moved / "pack", layers);
        for (const auto* name : {"normal.svg", "mask.svg", "alt.svg", "rule.svg", "dialog.rml"})
            if (!fs::is_regular_file(layerPath.parent_path() / name))
                throw std::runtime_error("Moved pack missing layered resources");
        if (!fs::is_regular_file(path.parent_path() / "image.svg"))
            throw std::runtime_error("Moved pack must preserve relative image references");
        fs::remove(moved / "assets/image.svg");
        bool rejected = false;
        try {
            AssetDatabase broken(Project::load(moved / "project.azureproject"));
            broken.refresh();
        } catch (const std::exception&) { rejected = true; }
        if (!rejected) throw std::runtime_error("Missing scene image must fail project validation");
        fs::remove_all(temp);
        std::cout << "2D dependencies, rule invalidation, moved pack and missing image rejection passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        std::error_code ignored;
        fs::remove_all(temp, ignored);
        return 1;
    }
}
