#include "ReloadFixture.hpp"
#include "assets/DebouncedChanges.hpp"
#include "assets/MaterialData.hpp"
#include "render/SubmissionRetirement.hpp"
#include <atomic>

using namespace reload_test;
namespace {
struct Lifetime {
    unsigned& releases;
    ~Lifetime() { ++releases; }
};
struct Owner {
    const std::thread::id id = std::this_thread::get_id();
    unsigned releases = 0;
    std::unique_ptr<Lifetime> live{new Lifetime{releases}};
    SubmissionRetirement retired;
    std::vector<std::string> programs;
    std::vector<std::pair<fs::path, std::weak_ptr<const void>>> generations;
    unsigned pendingFrames = 0;
};
struct Revision final : StagedRenderReload {
    Owner& owner;
    const RenderReloadBatch& batch;
    Revision(Owner& target, const RenderReloadBatch& candidate) : owner(target), batch(candidate) {
        require(owner.id != std::this_thread::get_id(), "Pipeline creation ran on the owner");
        for (const auto& name : batch.programs)
            require(fs::file_size(batch.directory / name) > 20, "Empty candidate program");
    }
    bool prepare() override {
        require(owner.id == std::this_thread::get_id(), "Wrong submission thread");
        if (!owner.pendingFrames) return true;
        --owner.pendingFrames;
        return false;
    }
    void publish() override {
        require(owner.id == std::this_thread::get_id(), "Published from worker");
        owner.programs = batch.programs;
        owner.generations.emplace_back(batch.directory, batch.directoryLease);
        owner.retired.replace(owner.live, std::unique_ptr<Lifetime>(new Lifetime{owner.releases}), 12);
    }
};
}
int main(int argc, char** argv) try {
    require(argc == 2, "Expected shader catalog");
    DebouncedChanges<std::string> gate(60ms);
    const auto start = std::chrono::steady_clock::now();
    gate.baseline("a");
    require(!gate.observe("b", start) && !gate.observe("c", start + 55ms) &&
            !gate.observe("c", start + 112ms) && gate.observe("c", start + 115ms) &&
            !gate.observe("c", start + 120ms), "Debounce is not trailing-edge");
    Workspace workspace(argv[1], {"hud.vert.spv", "hud.frag.spv", "shadow_bounds.comp.spv"});
    workspace.options.outputs = {"hud.vert.spv", "hud.frag.spv", "shadow_bounds.comp.spv"};
    const auto vertex = workspace.sources / "hud.vert", fragment = workspace.sources / "hud.frag";
    const auto include = workspace.sources / "adjust.glsl", compute = workspace.sources / "shadow_bounds.comp";
    const auto material = workspace.root / "test.azurematerial";
    const auto shader = replace(replace(read(fragment), "#version 450", "#version 450\n"
        "#extension GL_GOOGLE_include_directive : require\n#include \"adjust.glsl\""),
        "outputColor = vertexColor;", "outputColor = adjust(vertexColor);");
    const auto original = read(workspace.binaries / "hud.frag.spv");
    const auto base = read(vertex), kernel = read(compute);
    const std::string neutral = "vec4 adjust(vec4 c){return c;}\n";
    save(include, neutral);
    save(fragment, shader);
    const auto document = MaterialData::defaults("azure.pbr").encode();
    save(material, document.dump());
    workspace.options.materials.push_back(material);
    Owner owner;
    std::atomic<bool> reject{false};
    {
        RenderReloadService service(workspace.options, [&](const RenderReloadBatch& batch) {
            if (reject.exchange(false)) throw std::runtime_error("Injected PSO failure");
            return std::make_unique<Revision>(owner, batch);
        });
        const auto& status = service.status();
        const auto entries = [&] { return service.diagnostics().query().at("entries"); };
        const auto until = [&](auto condition) {
            const auto deadline = std::chrono::steady_clock::now() + 12s;
            while (!condition()) {
                service.poll();
                if (std::chrono::steady_clock::now() > deadline)
                    throw std::runtime_error("Reload stalled: " + entries().dump());
                std::this_thread::sleep_for(1ms);
            }
        };
        until([&] { return status.ready; });
        save(include, "vec4 adjust(vec4 c){return vec4(c.bgr,c.a);}\n");
        until([&] { return status.generation == 1; });
        require(owner.programs == std::vector<std::string>{"hud.frag.spv"} && status.compilations == 1,
                "An include must compile only its consumer");
        require(!owner.releases && owner.retired.pending() == 1, "Old pipeline retired before completion");
        owner.retired.complete(11);
        require(!owner.releases, "Wrong retirement serial");
        owner.retired.complete(12);
        require(owner.releases == 1 && !owner.retired.pending(), "Completed pipeline not retired");
        save(include, "vec4 adjust(vec4 c){\n return + ;\n}\n");
        until([&] { return status.failures == 1; });
        require(owner.generations.back().second.use_count() == 1, "Syntax rejection retained a program");
        auto issue = entries().at(0);
        require(issue["code"] == "ShaderSyntax" && issue["line"] == 2 &&
                fs::equivalent(fs::u8path(issue.at("path").get<std::string>()), include) && status.generation == 1,
                "Wrong GLSL include diagnostic: " + issue.dump());
        save(include, neutral);
        save(vertex, replace(replace(base, "location = 1", "location = 3"),
                             "#version 450", "#version 450 // unrelated edit"));
        until([&] { return status.failures == 2; });
        require(owner.generations.back().second.use_count() == 1, "Vertex rejection retained a program");
        require(entries()[0]["code"] == "ShaderInterface" && entries()[0]["line"] == 4 && status.generation == 1,
                "Accepted incompatible vertex input");
        save(vertex, replace(base, "vertexColor = color", "vertexColor = color.bgra"));
        save(compute, replace(kernel, "local_size_x=4", "local_size_x=8"));
        until([&] { return status.failures == 3; });
        require(owner.generations.back().second.use_count() == 1, "Compute rejection retained a program");
        require(entries()[0]["code"] == "ShaderInterface" && entries()[0]["line"] == 5,
                "Accepted compute group-size change");
        save(compute, replace(kernel, "vec4 depths=textureGather", "vec4 depths=0.8*textureGather"));
        until([&] { return status.generation == 2; });
        require(entries().empty() && owner.programs.size() == 3, "Failed edits must be retried as one revision");
        save(material, "{\n    broken\n}");
        until([&] { return status.failures == 4; });
        require(owner.generations.back().second.use_count() == 1, "Material rejection retained a program");
        require(entries()[0]["line"] == 2 && entries()[0]["source"] == "material.reload", "Bad material diagnostic");
        auto next = document;
        next["parameters"]["baseColor"] = {0.1, 0.5, 0.9, 1.0};
        const auto prior = status.compilations;
        save(material, next.dump());
        until([&] { return status.generation == 3; });
        require(entries().empty() && prior == status.compilations, "Material edit recompiled shaders");
        reject = true;
        save(fragment, shader + "\n// rejected\n");
        until([&] { return status.failures == 5; });
        require(owner.generations.back().second.use_count() == 1, "PSO rejection retained a program");
        require(status.generation == 3 && entries()[0]["code"] == "PipelineBuild", "Replaced a failed PSO");
        owner.pendingFrames = 5;
        save(fragment, shader + "\n// stale\n");
        until([&] { return owner.pendingFrames == 4; });
        save(fragment, shader + "\n// newest\n");
        until([&] { return status.generation == 4; });
        require(status.discarded == 1 && owner.releases == 4 && entries().empty(), "Stale revision published");
        require(original == read(workspace.binaries / "hud.frag.spv"), "Overwrote a production binary");
        std::cout << "published=" << status.generation << " compilations=" << status.compilations
                  << " rejected=" << status.failures << " stale=" << status.discarded << " diagnostics=0\n";
    }
    for (const auto& [path, lease] : owner.generations) {
        require(lease.expired(), "Still retained by " + std::to_string(lease.use_count()) + " leases: " + path.u8string());
        require(!fs::exists(path), "Shader directory survived release: " + path.u8string());
    }
    workspace.checkRetirement();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
