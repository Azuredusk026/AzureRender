#include "runtime/LevelSession.hpp"
#include "runtime/LevelSourceReload.hpp"
#include "render/reload/RenderReloadOptions.hpp"
#include "resources/ResourceLocator.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "assets/AssetDecodeBatch.hpp"
#include "assets/GltfLoader.hpp"
#include "assets/MaterialPixelStorage.hpp"
#include "render/ViewFogBindingJson.hpp"
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <set>
#include <string_view>
namespace azurerender {
namespace {
using LoadClock = std::chrono::steady_clock;

double millisecondsBetween(LoadClock::time_point start, LoadClock::time_point end) {
    return std::chrono::duration<double, std::milli>(end - start).count();
}

struct LevelMeshLoad {
    double decodeMs = 0, pixelsMs = 0;
    std::size_t meshesRead = 0;
};

LevelMeshLoad prepareLevelMeshes(Level& level, const std::function<void()>& check, bool animatedOnly = false) {
    std::set<std::string> animated;
    if (animatedOnly) {
        for (const auto& node : level.scene.nodes) {
            const auto c = level.components.find(node.id);
            if (c != level.components.end() && c->second.contains("azure.animator"))
                animated.insert(node.resourceId);
        }
    }
    ImmutableBytePool pixelPool;
    LevelMeshLoad timing;
    std::vector<std::pair<std::string, std::string>> sources;
    std::set<std::string> seen;
    for (const auto& resource : level.scene.resources) {
        if (animatedOnly && !animated.count(resource.id)) continue;
        auto key = resource.path.lexically_normal().generic_u8string();
        if (!level.preparedMeshes.count(key) && seen.insert(key).second)
            sources.emplace_back(std::move(key), resource.path.u8string());
    }
    const auto workers = detail::decodeConcurrency(4);
    const auto batch = workers * 4;
    const auto publish = [&](std::size_t index, std::shared_ptr<LoadedAsset> mesh) {
        if (const auto* mode = std::getenv("AZURERENDER_LEVEL_PIXEL_JOBS");
                mode && std::string_view(mode) == "1" && mesh->materials.size() >= 4) {
            // Worker-owned pools compress independent materials. The owner
            // adopts prepared bytes in source order, retaining cross-mesh sharing.
            check();
            detail::decodeAssetBatch(mesh->materials.size(), workers, [&](std::size_t i) {
                ImmutableBytePool local;
                prepareMaterialPixels(mesh->materials[i], local);
            });
        }
        for (auto& material : mesh->materials) {
            check();
            prepareMaterialPixels(material, pixelPool);
        }
        check();
        level.preparedMeshes.emplace(sources[index].first, std::move(mesh));
        ++timing.meshesRead;
    };
    if (sources.size() > batch && detail::useDecodeWindow()) {
        const auto start = LoadClock::now();
        detail::decodeAssetWindow(sources.size(), workers, batch / 2, [&](std::size_t index) {
            check();
            return std::make_shared<LoadedAsset>(loadGltfAsset(sources[index].second));
        }, [&](std::size_t index, std::shared_ptr<LoadedAsset> mesh) {
            const auto ready = LoadClock::now();
            publish(index, std::move(mesh));
            timing.pixelsMs += millisecondsBetween(ready, LoadClock::now());
        });
        timing.decodeMs = millisecondsBetween(start, LoadClock::now()) - timing.pixelsMs;
        return timing;
    }
    for (std::size_t first = 0; first < sources.size(); first += batch) {
        check();
        const auto count = std::min(batch, sources.size() - first);
        std::vector<std::shared_ptr<LoadedAsset>> meshes(count);
        const auto decodeStart = LoadClock::now();
        detail::decodeAssetBatch(count, workers, [&](std::size_t i) {
            check();
            meshes[i] = std::make_shared<LoadedAsset>(loadGltfAsset(sources[first + i].second));
        });
        const auto decoded = LoadClock::now();
        timing.decodeMs += millisecondsBetween(decodeStart, decoded);
        for (std::size_t i = 0; i < count; ++i) {
            publish(first + i, std::move(meshes[i]));
        }
        timing.pixelsMs += millisecondsBetween(decoded, LoadClock::now());
    }
    return timing;
}

void assignLegacyResourceKey(Level& level,const AssetDatabase& assets){
    if(!level.resourceKey.empty())return;
    if(level.scene.viewFog.analytic)level.resourceKey+="fogAnalytic:"+nlohmann::json(level.scene.viewFog).dump();
    for(const auto& resource:level.scene.resources){
        level.resourceKey+=resource.path.lexically_normal().generic_u8string()+":";
        for(const auto& record:assets.records())if(record.second.path==resource.path)level.resourceKey+=std::to_string(record.second.fingerprint);
    }
    if(!level.scene.viewFog.asset.empty()){
        level.resourceKey+="viewFog:"+level.scene.viewFog.asset;
        for(const auto& record:assets.records())if(record.second.path==std::filesystem::u8path(level.scene.viewFog.asset))
            level.resourceKey+=":"+std::to_string(record.second.fingerprint);
    }
}
Level loadProjectLevel(const Project& project, const AssetDatabase& assets, const std::string& reference) {
    const auto path=assets.resolveReference(reference);
    if(path.extension()==".azurelevel") return Level::load(path, assets);
    Level level;
    level.scene=project.loadScene(path, assets);
    assignLegacyResourceKey(level, assets);
    return level;
}
}

std::shared_ptr<const LoadedAsset> resolveAnimationMesh(const Level* level, const std::filesystem::path& path) {
    if (level) {
        const auto it = level->preparedMeshes.find(path.lexically_normal().generic_u8string());
        if (it != level->preparedMeshes.end()) return it->second;
    }
    // Standalone tools and dynamically introduced resources have no preloaded entry.
    return std::make_shared<const LoadedAsset>(loadGltfAsset(path.u8string()));
}

ProjectStartup::ProjectStartup(Project project)
    : project_(std::move(project)), assets_(project_) {
    const auto start = LoadClock::now();
    assets_.refresh();
    const auto indexed = LoadClock::now();
    level_=loadProjectLevel(project_, assets_, project_.startupScene);
    prepareLevelMeshes(level_, [] {}, true);
    const auto& index = assets_.refreshStatistics();
    RuntimeDiagnostics::instance().info("startup", "Project startup assets: indexMs="
        + std::to_string(millisecondsBetween(start, indexed))
        + ", levelMs=" + std::to_string(millisecondsBetween(indexed, LoadClock::now()))
        + ", sourceBytes=" + std::to_string(index.sourceBytesRead)
        + ", filesRead=" + std::to_string(index.filesRead));
}
LevelSession::LevelSession(Project project, RuntimeLifecycle& runtime)
    : LevelSession(ProjectStartup(std::move(project)), runtime) {}
LevelSession::LevelSession(const ProjectStartup& startup, RuntimeLifecycle& runtime)
    : project_(startup.project()), runtime_(runtime), assets_(startup.assets()) {
    commit(startup.level(), project_.startupScene);
    if (liveRenderReloadRequested()) {
        auto options = RenderReloadSettings::development(ResourceLocator().shaderDirectory());
        options.outputPrefixes = {"mesh", "outline", "background", "shadow.", "shadow_bindless.",
                                  "shadow_compute.", "opaque_", "sky_material.", "character_snapshot", "surface_radiance"};
        setRenderReload(std::move(options));
    }
    nextPoll_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
}
LevelSession::~LevelSession(){
    if(cancelled_)*cancelled_=true;
    sources_.reset();
    if(work_.valid())work_.wait();
}
void LevelSession::setRenderReload(RenderReloadSettings settings) {
    sources_ = settings.enabled() ? std::make_unique<SourceWatch>(*this, std::move(settings)) : nullptr;
}
const RenderReloadService* LevelSession::renderReload() const noexcept {
    return sources_ ? sources_->service.get() : nullptr;
}
void LevelSession::request(std::string reference){
    ++generation_;if(cancelled_)*cancelled_=true;pending_=std::move(reference);preload_.reset();preparing_.reset();error_.clear();
}
void LevelSession::preload(const std::string& reference){
    if(preloaded(reference))return;
    prepared_.erase(reference);
    ++generation_;if(cancelled_)*cancelled_=true;preparing_.reset();preload_=reference;error_.clear();
}
void LevelSession::cancelPending(){++generation_;if(cancelled_)*cancelled_=true;pending_.reset();preload_.reset();preparing_.reset();}
void LevelSession::startWork(const std::string& reference,bool refresh){
    work_ = prepareCandidate(reference, refresh);
}
std::future<LevelSession::Candidate> LevelSession::prepareCandidate(const std::string& reference, bool refresh) {
    auto database=assets_;const auto project=project_;const auto generation=generation_;
    auto retired=std::move(retiredRefresh_);retiredRefresh_.reset();
    cancelled_=std::make_shared<std::atomic<bool>>(false);auto cancelled=cancelled_;
    const auto* live = SceneProgramSettings::get(&level_.scene.renderSettings);
    const auto activeKey = live ? live->sourceKey : level_.resourceKey;
    const auto meshes = level_.preparedMeshes;
    const auto lease = live ? live->lease : nullptr;
    const auto directory = live ? live->directory : std::string{};
    return std::async(std::launch::async,[database=std::move(database),project,reference,generation,refresh,
        cancelled,activeKey,meshes,lease,directory,retired=std::move(retired)]()mutable{
        // Explicit reset keeps large destruction on the worker even when the
        // async callable's shared state is later released by main-thread get().
        retired.reset();
        auto check=[&]{if(*cancelled)throw std::runtime_error("Level preparation cancelled");};
        check();
        const auto start = LoadClock::now();
        database.refresh(false,check);
        check();
        const auto indexed = LoadClock::now();
        auto level=loadProjectLevel(project,database,reference);
        const auto resolved = LoadClock::now();
        if(level.resourceKey==activeKey)level.preparedMeshes=meshes;
        const auto timing = (!refresh || level.resourceKey != activeKey)
            ? prepareLevelMeshes(level, check) : LevelMeshLoad{};
        if (lease) SourceWatch::selectPrograms(level, directory, lease);
        check();
        if (!refresh || timing.meshesRead != 0) {
            const auto& index = database.refreshStatistics();
            RuntimeDiagnostics::instance().info("startup", "Level asset preparation: indexMs="
                + std::to_string(millisecondsBetween(start, indexed))
                + ", levelMs=" + std::to_string(millisecondsBetween(indexed, resolved))
                + ", meshDecodeMs=" + std::to_string(timing.decodeMs)
                + ", immutablePixelsMs=" + std::to_string(timing.pixelsMs)
                + ", sourceBytes=" + std::to_string(index.sourceBytesRead)
                + ", meshesRead=" + std::to_string(timing.meshesRead));
        }
        return Candidate{std::move(database),std::move(level),reference,generation,refresh};
    });
}
bool LevelSession::accept(Candidate candidate){
    // The renderer prepares against the candidate without publishing its database.
    commit(std::move(candidate.level),candidate.reference);assets_=std::move(candidate.assets);error_.clear();return true;
}
void LevelSession::replaceRuntime(const Level& level) {
    // Only the immutable, successfully installed level may reuse its decoded transforms.
    // Fresh candidates and nodes with additional bindings take the full installation path.
    const auto* setting = std::getenv("AZURERENDER_REUSE_LEVEL_COMPONENTS");
    const bool reuse = &level == &level_ && setting && std::string_view(setting) == "1";
    runtime_.replaceScene(level.scene, [&](auto& runtime) {
        for (const auto& [id, components] : level.components) {
            const auto entity = runtime.entity(id);
            if (reuse && components.contains("azure.transform") &&
                (components.size() == 1 || (components.size() == 2 && components.contains("azure.renderable")))) {
                // loadScene already installed the authored TRS. Restore all renderable
                // fields from the envelope, including visibility without a resource.
                if (components.size() == 2)
                    runtimeComponentRegistry().install("azure.renderable", runtime.world(), entity,
                                                       components.at("azure.renderable"));
            } else {
                installComponents(runtime.world(), entity, components);
            }
        }
        if (prepare_) prepare_(level);
    });
}
void LevelSession::commit(Level candidate, const std::string& reference) {
    const auto start=std::chrono::steady_clock::now();
    replaceRuntime(candidate);
    level_ = std::move(candidate); reference_ = reference; ++revision_;
    commitMilliseconds_=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
}
void LevelSession::reopen() {
    const auto start = std::chrono::steady_clock::now();
    replaceRuntime(level_);
    ++revision_;
    commitMilliseconds_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
bool LevelSession::poll() {
    try {
        if(runtime_.state()==RuntimeLifecycle::State::Stopped){cancelPending();return false;}
        if (sources_ && !loading()) {
            const auto before = revision_;
            sources_->poll();
            if (before != revision_) return true;
            if (sources_->service && sources_->service->status().busy) return false;
        }
        if(work_.valid()){
            if(work_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
                nextPoll_=std::chrono::steady_clock::now()+std::chrono::milliseconds(500);
                try{
                    auto candidate=work_.get();
                    if(candidate.generation==generation_){
                        if(candidate.refresh){
                            if(candidate.level.reloadKey()!=level_.reloadKey()){prepared_.clear();preparing_=std::move(candidate);}
                            else{
                                std::swap(assets_,candidate.assets);
                                retiredRefresh_=std::move(candidate);
                                error_.clear();
                            }
                        }else{
                            preparing_=std::move(candidate);
                        }
                    }
                }catch(const std::exception&){if(cancelled_ && !*cancelled_)throw;}
            }
        }
        if(preparing_){
            if(!upload_ || upload_(preparing_->level)){
                if(preparing_->refresh){auto candidate=std::move(*preparing_);preparing_.reset();return accept(std::move(candidate));}
                // A freshly scanned request owns the current database snapshot.
                // Comparing it with the active snapshot would reject legitimate
                // edits made before switching and restart preparation forever.
                if(pending_ && *pending_==preparing_->reference
                    && (!ready_ || ready_(preparing_->level))){
                    auto candidate=std::move(*preparing_);preparing_.reset();
                    pending_.reset();return accept(std::move(candidate));
                }
                if(prepared_.size()>=2)prepared_.erase(prepared_.begin());
                const auto reference=preparing_->reference;
                prepared_.insert_or_assign(reference,std::move(*preparing_));preparing_.reset();
            }else return false;
        }
        if(pending_){
            const auto reference=*pending_;
            if (reference == reference_) {
                pending_.reset();
                reopen();
                error_.clear();
                return true;
            }
            if(auto found=prepared_.find(reference);found!=prepared_.end() && preloaded(reference)){
                auto candidate=found->second;pending_.reset();return accept(std::move(candidate));
            }
            prepared_.erase(reference);
            if(!work_.valid())startWork(reference,false);
        }else if(preload_){if(!work_.valid()){const auto reference=*preload_;preload_.reset();startWork(reference,false);}}
        else if(automaticRefresh_ && !work_.valid() && std::chrono::steady_clock::now()>=nextPoll_){startWork(reference_,true);}
    } catch (const std::exception& error) {
        pending_.reset();
        preload_.reset();preparing_.reset();
        if (error_ != error.what()) RuntimeDiagnostics::instance().warning("runtime", error.what());
        error_ = error.what();
    }
    return false;
}
} // namespace azurerender
