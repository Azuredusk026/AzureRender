#include "runtime/AssetDatabase.hpp"
#include "runtime/LevelSkyMaterial.hpp"
#include "runtime/AssetSourceCache.hpp"
#include "runtime/Level.hpp"
#include "runtime/LuaLibrarySet.hpp"
#include "assets/TextureImportSettings.hpp"
#include "assets/Scene2D.hpp"
#include "assets/AssetFormatRegistry.hpp"
#include "foundation/NativeFilePath.hpp"
#include "runtime/AnimationStateMachine.hpp"
#include <algorithm>
#include <fstream>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>
#include <future>
#include <iomanip>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace azurerender {
namespace {
using Json = nlohmann::json;
std::string bytes(const std::filesystem::path& path, const std::function<void()>& check={}) {
    std::ifstream input(path, std::ios::binary|std::ios::ate);
    if (!input) {
#ifdef _WIN32
        const auto nativeError=GetLastError();
        throw std::runtime_error("Cannot read asset: " + path.u8string()+" (Windows error "+std::to_string(nativeError)+")");
#else
        throw std::runtime_error("Cannot read asset: " + path.u8string());
#endif
    }
    const auto size=input.tellg();if(size<0)throw std::runtime_error("Cannot size asset: "+path.u8string());
    std::string data(static_cast<std::size_t>(size),'\0');input.seekg(0);
    for(std::size_t offset=0;offset<data.size();){
        if(check)check();const auto count=std::min<std::size_t>(1024*1024,data.size()-offset);
        input.read(data.data()+offset,static_cast<std::streamsize>(count));offset+=count;
    }
    if (!input) throw std::runtime_error("Asset read failed: " + path.u8string());
    return data;
}
// Windows keeps a bounded set of immutable source handles until their
// snapshots are compared or published. A sharing conflict falls back to
// the regular two-read path. No handle escapes the current refresh.
struct VerifiedInput {
    std::shared_ptr<void> handle;
    std::string bytes;
};

bool useIndexWindow() {
#ifdef _WIN32
    const auto* enabled = std::getenv("AZURERENDER_INDEX_WINDOW");
    return enabled && std::strcmp(enabled, "1") == 0;
#else
    return false;
#endif
}

// Directory enumeration on Windows already supplies sizes and write times.
// Use them only as hints. Confirm every borrowed entry again at publication.
bool useRefreshWindow() {
#if defined(_WIN32) && defined(_MSC_VER)
    const auto* flag = std::getenv("AZURERENDER_REFRESH_WINDOW");
    return flag && std::strcmp(flag, "1") == 0;
#else
    return false;
#endif
}

struct ObservedFile {
    std::filesystem::file_time_type time;
    std::uintmax_t size;
};
std::string cacheBytes(const std::filesystem::path& path, std::shared_ptr<void>* hold = nullptr) {
#ifdef _WIN32
    const auto fail=[&](const char* message){
        const auto error=GetLastError();
        throw std::filesystem::filesystem_error(message,path,
            std::error_code(static_cast<int>(error),std::system_category()));
    };
    const auto input=CreateFileW(path.c_str(),GENERIC_READ,
        hold ? FILE_SHARE_READ : FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
    if(input==INVALID_HANDLE_VALUE)fail("Cannot read asset cache");
    std::shared_ptr<void> guard(input, [](HANDLE file) { CloseHandle(file); });
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(input,&size))fail("Cannot size asset cache");
    if(size.QuadPart<0 || static_cast<std::uint64_t>(size.QuadPart)>std::string().max_size())
        throw std::runtime_error("Asset cache size exceeds addressable storage: "+path.u8string());
    std::string data(static_cast<std::size_t>(size.QuadPart),'\0');
    for(std::size_t offset=0;offset<data.size();){
        const auto count=static_cast<DWORD>(std::min<std::size_t>(1024*1024,data.size()-offset));
        DWORD received=0;
        if(!ReadFile(input,data.data()+offset,count,&received,nullptr))fail("Asset cache read failed");
        if(received!=count)throw std::runtime_error("Incomplete asset cache read: "+path.u8string());
        offset+=received;
    }
    if (hold) *hold = std::move(guard);
    return data;
#else
    (void)hold;
    return bytes(path);
#endif
}
std::uint64_t hash(std::string_view data, std::uint64_t result = 14695981039346656037ULL) {
    for (const unsigned char c : data) { result ^= c; result *= 1099511628211ULL; }
    return result;
}
std::string readIndexSource(const std::filesystem::path& path, std::shared_ptr<void>* hold = nullptr) {
    try { return cacheBytes(path, hold); }
    catch (const std::filesystem::filesystem_error&) {
        // Preserve the source diagnostics when the fast read is unavailable.
        return bytes(path);
    }
}
bool retainSourceSnapshot(const Json& metadata) {
    const auto settings = metadata.find("settings");
    if (settings == metadata.end() || !settings->contains("retainSourceSnapshot")) return true;
    return settings->at("retainSourceSnapshot").get<bool>();
}
// Workers only inspect immutable inputs. The owner publishes in directory order
// and runs all cancellation callbacks. Each group joins before its storage dies.
template<class Inspect>
void inspectBatch(std::size_t count, Inspect inspect, unsigned readersCount = 4) {
    std::atomic<std::size_t> next{0};
    const auto run = [&] {
        for (;;) {
            const auto index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= count) return;
            inspect(index);
        }
    };
    std::vector<std::future<void>> readers;
    readers.reserve(readersCount - 1);
    if (count >= 64) {
        for (unsigned worker = 1; worker < readersCount; ++worker) {
            try { readers.push_back(std::async(std::launch::async, run)); }
            catch (const std::system_error&) { break; }
        }
    }
    run();
    for (auto& reader : readers) reader.get();
}
void write(const std::filesystem::path& path, const std::string& data) {
    std::filesystem::create_directories(path.parent_path());
    auto temporary = path;temporary += ".tmp";
    { std::ofstream output(temporary, std::ios::binary); output << data; output.flush();
      if (!output) throw std::runtime_error("Cannot write asset file: " + path.u8string()); }
    std::filesystem::copy_file(temporary, path, std::filesystem::copy_options::overwrite_existing);
    std::filesystem::remove(temporary);
}
std::string uuid() {
    std::random_device random;
    std::ostringstream out; out << std::hex << std::setfill('0');
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out << '-';
        unsigned value = random() & 255;
        if (i == 6) value = (value & 15) | 64;
        if (i == 8) value = (value & 63) | 128;
        out << std::setw(2) << value;
    }
    return out.str();
}
Json createAssetMetadata(const std::filesystem::path& sidecar) {
    namespace fs = std::filesystem;
    Json created = {{"schemaVersion", 1}, {"id", uuid()}, {"settings", Json::object()}, {"dependencies", Json::array()}};
    const auto id = created.at("id").get<std::string>();
    auto staging = sidecar;
    staging += "." + id + ".tmp";
    const auto cleanup = [&] { std::error_code ignored; fs::remove(staging, ignored); };
    try {
        std::ofstream output(staging, std::ios::binary | std::ios::trunc);
        output << created.dump(2);
        output.close();
        if (!output) throw std::runtime_error("Cannot write asset metadata: " + sidecar.u8string());
        std::error_code error;
#ifdef _WIN32
        if (!MoveFileExW(nativeFilePath(staging).c_str(), nativeFilePath(sidecar).c_str(), 0))
            error = {static_cast<int>(GetLastError()), std::system_category()};
#else
        fs::create_hard_link(staging, sidecar, error);
        if (!error) cleanup();
#endif
        if (!error) return created;
        if (fs::is_regular_file(sidecar)) {
            cleanup();
            return Json::parse(bytes(sidecar));
        }
        throw fs::filesystem_error("Cannot publish asset metadata", staging, sidecar, error);
    } catch (...) { cleanup(); throw; }
}
void writeCache(const std::filesystem::path& path, const std::string& data) {
    namespace fs=std::filesystem;
    // Validate the complete immutable payload before reserving staging space.
    if(fs::is_regular_file(path)&&cacheBytes(path)==data)return;
    fs::create_directories(path.parent_path());
    fs::path staging;
    for(unsigned attempt=0;attempt<8 && staging.empty();++attempt){
        auto token=uuid();token.erase(std::remove(token.begin(),token.end(),'-'),token.end());
        const auto candidate=path.parent_path().parent_path()/(token.substr(0,16)+".tmp");
        if(fs::create_directory(candidate))staging=std::move(candidate);
    }
    if(staging.empty())throw std::runtime_error("Cannot reserve asset cache staging: "+path.u8string());
    const auto payload=staging/"payload";
    const auto cleanup=[&]{std::error_code ignored;fs::remove(payload,ignored);fs::remove(staging,ignored);};
    try{
        {std::ofstream output(payload,std::ios::binary|std::ios::trunc);
         output.write(data.data(),static_cast<std::streamsize>(data.size()));output.flush();output.close();
         if(!output)throw std::runtime_error("Cannot write asset cache: "+path.u8string());}
        std::error_code error;
#ifdef _WIN32
        if(!MoveFileExW(nativeFilePath(payload).c_str(),nativeFilePath(path).c_str(),0))
            error={static_cast<int>(GetLastError()),std::system_category()};
#else
        fs::rename(payload,path,error);
#endif
        // Preserve a complete immutable winner. Replacing identical files on
        // Windows can disrupt readers while multiple planners publish.
        if(error && fs::is_regular_file(path)){
            if(cacheBytes(path)==data)error.clear();
#ifdef _WIN32
            else if(MoveFileExW(nativeFilePath(payload).c_str(),nativeFilePath(path).c_str(),MOVEFILE_REPLACE_EXISTING))
                error.clear();
            else error={static_cast<int>(GetLastError()),std::system_category()};
#endif
        }
        if(error)throw fs::filesystem_error("Cannot publish asset cache",payload,path,error);
        cleanup();
    }catch(...){cleanup();throw;}
}
void cache(const std::filesystem::path& path, const AssetRecord& record,
           const VerifiedInput* verified = nullptr, bool bulk = false) {
    const auto fresh = verified ? std::string{} : bulk ? readIndexSource(record.path) : bytes(record.path);
    const auto& source = verified ? verified->bytes : fresh;
    if (!verified && hash(source) != record.contentHash) throw std::runtime_error("Asset changed during import: " + record.path.u8string());
    if(std::filesystem::is_regular_file(path)){
        const auto prior=cacheBytes(path);
        const bool legacyLarge=prior.substr(0,8)=="AZCACHE1"&&source.size()>=kAssetCacheCompressionMinimum&&source.size()<=kAssetCacheCompressionMaximum
            &&std::filesystem::hard_link_count(path)==1;
        if(!legacyLarge&&assetSourceCacheMatches(prior,record.fingerprint,source))return;
    }
    writeCache(path,encodeAssetSourceCache(source,record.fingerprint));
}
std::vector<std::string> discoverAssetReferences(const Json& document,const std::string& extension,
    const std::string& virtualPath,const Project& project) {
    std::vector<std::string> references;
    const auto relativeReference=[&](const std::string& uri) {
        const auto slash=virtualPath.find(":/");
        const auto relative=(std::filesystem::u8path(virtualPath.substr(slash+2)).parent_path()/std::filesystem::u8path(uri)).lexically_normal();
        const auto reference=virtualPath.substr(0,slash+2)+relative.generic_u8string();
        static_cast<void>(project.resolve(reference));references.push_back(reference);
    };
    if(extension==".azure2d") {
        for (const auto& file : Scene2D::parse(document).dependencies()) relativeReference(file);
    }
    if(extension==".azscript") {
        if(!document.is_object() || !document.at("schemaVersion").is_number_integer() || document.at("schemaVersion")!=1
            || !document.at("type").is_string() || !std::regex_match(document.at("type").get<std::string>(),std::regex("[A-Za-z_][A-Za-z0-9_]*(\\.[A-Za-z_][A-Za-z0-9_]*)+")))
            throw std::invalid_argument("Invalid managed script asset schema or type");
        for(const auto& field:document.items())if(field.key()!="schemaVersion" && field.key()!="type" && field.key()!="assembly")
            throw std::invalid_argument("Unknown managed script asset field");
        if(document.contains("assembly")) {
            const auto reference=document.at("assembly").get<std::string>();
            if(reference.empty())throw std::invalid_argument("Managed assembly reference is empty");
            references.push_back(reference);
        }
    }
    if(extension==kLuaLibrarySetExtension)
        return luaLibraryReferences(document);
    if(extension==".gltf" || extension==".azurelevel" || extension==".azureprefab" || extension==".azscene" || extension==".azurematerial") {
        const auto walk=[&](const Json& value,auto&& self)->void {
            if(value.is_object())for(const auto& field:value.items()) {
                if(field.key()=="azure.script"&&field.value().is_object()) {
                    const auto data=field.value().find("data");
                    if(data!=field.value().end()&&data->is_object()){
                        const auto librarySet=data->find("librarySet");
                        if(librarySet!=data->end()&&librarySet->is_string())
                            references.push_back(librarySet->get<std::string>());
                    }
                }
                if((field.key()=="asset" || field.key()=="prefab")&&field.value().is_string())references.push_back(field.value().get<std::string>());
                else if(field.key()=="reflectionProbe"&&field.value().is_object())references.push_back(field.value().at("texture").get<std::string>());
                else if(field.key()=="materialSlots"&&field.value().is_object()){for(const auto& slot:field.value().items())references.push_back(slot.value().get<std::string>());}
                else self(field.value(),self);
            }
            else if(value.is_array())for(const auto& child:value)self(child,self);
        };
        walk(document,walk);
        if(extension==".gltf")for(const auto* key:{"buffers","images"})
            for(const auto& object:document.value(key,Json::array())) {
                const auto uri=object.value("uri",std::string());
                if(uri.empty()||uri.rfind("data:",0)==0)continue;
                relativeReference(uri);
            }
    }
    return references;
}
}
std::vector<std::string> AssetDatabase::refresh(bool verifyAll,std::function<void()> check) {
    // Patterns are immutable and shared across scans, including concurrent
    // project planners. Compiling them per asset scales with directory size.
    static const std::regex uuidPattern("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}");
    statistics_={};
    std::map<std::string, AssetRecord> candidate;
    std::map<std::string, std::string> paths;
    std::map<std::filesystem::path,SourceState> sources;
    struct Entry {
        std::string virtualPath;
        std::filesystem::path path, sidecar;
        std::optional<Json> metadata;
    };
    const bool bulk = !check && sources_->empty() && useIndexWindow();
    const auto concurrency = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 8u);
    std::mutex budget;
    std::uintmax_t remainingBytes = 48u * 1024u * 1024u;
    unsigned remainingHandles = 128;
    std::map<std::string, VerifiedInput> verified;
    struct PreparedSource {
        std::filesystem::file_time_type sourceTime, metadataTime;
        std::uintmax_t size;
        Json metadata;
        std::string id, documentBytes;
        std::uint64_t contentHash, fingerprint, bytesRead;
        std::shared_ptr<void> handle;
    };
    const auto readsDocument = [](std::string_view extension) {
        return extension == ".gltf" || extension == ".azurelevel" || extension == ".azureprefab"
            || extension == ".azscript" || extension == kLuaLibrarySetExtension
            || extension == ".azurematerial" || extension == ".azure2d";
    };
    const auto prepare = [&](const Entry& entry, const std::string& extension,
                             std::filesystem::file_time_type sourceTime, std::uintmax_t size,
                             bool speculative) -> std::optional<PreparedSource> {
        const auto& sidecar = entry.sidecar;
        const auto observedMetadataTime = speculative ? std::filesystem::last_write_time(sidecar)
                                                      : std::filesystem::file_time_type{};
        Json meta;
        if (entry.metadata) meta = *entry.metadata;
        else if (speculative || std::filesystem::exists(sidecar)) meta = Json::parse(bytes(sidecar));
        else meta = createAssetMetadata(sidecar);
        if (!meta.at("schemaVersion").is_number_integer() || meta.at("schemaVersion") != 1) throw std::runtime_error("Unsupported asset metadata version");
        const auto id = meta.at("id").get<std::string>();
        if (!std::regex_match(id, uuidPattern))
            throw std::runtime_error("Invalid asset UUID: " + sidecar.u8string());
        if(meta.value("settings",Json::object()).contains("texture")) {
            const auto settings=TextureImportSettings::parse(meta.at("settings").at("texture"));
            meta["settings"]["texture"]=settings.describe();
        }
        // Snapshot policy controls persistence, not fingerprinting. Live assets
        // are hashed here too and readSource checks their content on every use.
        const auto metadataTime = speculative ? observedMetadataTime : std::filesystem::last_write_time(sidecar);
        bool retain = false;
        if (bulk && size >= 65536 && retainSourceSnapshot(meta)) {
            std::lock_guard lock(budget);
            if (size <= remainingBytes && remainingHandles) {
                remainingBytes -= size;
                --remainingHandles;
                retain = true;
            }
        }
        std::shared_ptr<void> handle;
        auto source = bulk ? readIndexSource(entry.path, retain ? &handle : nullptr) : bytes(entry.path,check);
        if (source.size() != size) handle.reset();
        const auto contentHash = hash(source);
        const auto settingsHash = hash(meta.value("settings", Json::object()).dump(), contentHash);
        const auto fingerprint = hash("importer-v1", settingsHash);
        const auto bytesRead = source.size();
        return PreparedSource{sourceTime, metadataTime, size, std::move(meta), id,
            (readsDocument(extension) || handle) ? std::move(source) : std::string{},
            contentHash, fingerprint, bytesRead, std::move(handle)};
    };
    const auto reuse = [&](const Entry& entry, const SourceState& state) {
        if (!candidate.emplace(state.id,AssetRecord{state.id,entry.virtualPath,entry.path,state.baseFingerprint,state.contentHash,{}}).second)
            throw std::runtime_error("Duplicate asset UUID: "+state.id);
        paths[entry.virtualPath]=state.id;
        sources[entry.path]=state;
        ++statistics_.filesReused;
    };
    const auto process = [&](Entry& entry, PreparedSource* prepared = nullptr) {
        const auto& virtualPath = entry.virtualPath;
        const auto& path = entry.path;
        const auto& sidecar = entry.sidecar;
        const auto time=std::filesystem::last_write_time(path);
        const auto size=std::filesystem::file_size(path);
        const auto extension=assetExtension(path);
        const bool unchanged = prepared && prepared->sourceTime == time && prepared->size == size
            && prepared->bytesRead == size
            && std::filesystem::exists(sidecar) && prepared->metadataTime == std::filesystem::last_write_time(sidecar);
        if (prepared) {
            statistics_.sourceBytesRead += prepared->bytesRead;
            ++statistics_.filesRead;
        }
        auto fresh = unchanged ? std::move(*prepared) : prepare(entry,extension,time,size,false).value();
        const auto& id = fresh.id;
        if (!unchanged) {
            statistics_.sourceBytesRead += fresh.bytesRead;
            ++statistics_.filesRead;
        }
        if (!candidate.emplace(id, AssetRecord{id,virtualPath,path,fresh.fingerprint,fresh.contentHash,{}}).second)
            throw std::runtime_error("Duplicate asset UUID: " + id);
        Json document;
        if (readsDocument(extension)) {
            try {
                document = Json::parse(fresh.documentBytes);
            } catch (const Json::parse_error& error) {
                throw std::runtime_error("Cannot parse asset " + virtualPath + ": " + error.what());
            }
        }
        if(extension==".azscene") {
            document={{"resources",Json::array()}};
            const auto scene=SceneDocument::load(path);
            if(!scene.reflectionProbe.texture.empty())document["reflectionProbe"]=scene.reflectionProbe;
            if(!scene.irradianceVolume.asset.empty()||!scene.irradianceVolume.variants.empty())
                document["irradianceVolume"]=scene.irradianceVolume;
            if(!scene.viewFog.asset.empty())document["viewFog"]=scene.viewFog;
            if (scene.renderSettings.sky.material)
                document["skyMaterial"] = encodeSkyMaterial(*scene.renderSettings.sky.material);
            if(!scene.renderSettings.grade.lut.asset.empty())document["gradeLut"]={{"asset",scene.renderSettings.grade.lut.asset}};
            for(const auto& resource:scene.resources)document["resources"].push_back({{"asset",resource.path.generic_u8string()}});
            document["nodes"]=Json::array();for(const auto& node:scene.nodes)if(!node.materialSlots.empty())document["nodes"].push_back({{"materialSlots",node.materialSlots}});
        }
        const auto& record=candidate.at(id);
        auto references=discoverAssetReferences(document,extension,virtualPath,project_);
        sources[path]={time,fresh.metadataTime,size,id,std::move(fresh.metadata),std::move(references),record.contentHash,record.fingerprint};
        if (fresh.handle)
            verified.emplace(id, VerifiedInput{std::move(fresh.handle),std::move(fresh.documentBytes)});
        paths[virtualPath] = id;
    };
    // Keep cancellable scans bounded. A changed or missing input always goes
    // through the owner's regular read, validation and metadata creation path.
    const bool collect = !check && sources_->empty();
    const bool incremental = !verifyAll && !sources_->empty();
    const bool window = incremental && useRefreshWindow();
    std::map<std::filesystem::path, ObservedFile> observed;
    using Observation = decltype(observed)::const_iterator;
    std::vector<Observation> borrowed;
    std::set<std::filesystem::path> parents;
    std::vector<Entry> entries;
    for (const auto& mount : project_.mounts) {
        const auto firstInMount = entries.size();
        const auto root = std::filesystem::weakly_canonical(mount.second);
        const auto prefix = mount.first + ":/";
        const auto resolve = [&](Entry& item) {
            const auto path = std::filesystem::weakly_canonical(item.path);
            const auto inside = path.lexically_relative(root);
            if (inside.empty() || *inside.begin() == "..")
                throw std::runtime_error("Project path escapes mount: " + item.virtualPath);
            item.path = path;
            item.sidecar = path;
            item.sidecar += ".azmeta";
        };
        const auto flush = [&] {
            std::vector<const SourceState*> hits(entries.size());
            std::vector<std::exception_ptr> errors(window ? entries.size() : 0);
            const auto inspect = [&](std::size_t i) {
                auto& item = entries[i];
                resolve(item);
                if (window && !std::as_const(observed).count(item.sidecar) && std::filesystem::is_symlink(item.sidecar))
                    throw std::runtime_error("Redirected asset metadata: " + item.sidecar.u8string());
                const auto found = sources_->find(item.path);
                if (found == sources_->end()) return;
                const auto& state = found->second;
                if (window) {
                    const auto& files = std::as_const(observed);
                    const auto source = files.find(item.path);
                    const auto meta = files.find(item.sidecar);
                    if (source != files.end() && meta != files.end() &&
                        source->second.time == state.sourceTime && source->second.size == state.size &&
                        meta->second.time == state.metadataTime)
                        hits[i] = &state;
                    return;
                }
                std::error_code error;
                if (state.sourceTime == std::filesystem::last_write_time(item.path)
                    && state.size == std::filesystem::file_size(item.path)
                    && state.metadataTime == std::filesystem::last_write_time(item.sidecar, error) && !error)
                    hits[i] = &state;
            };
            inspectBatch(entries.size(), [&](std::size_t i) {
                if (!window) { inspect(i); return; }
                try { inspect(i); }
                catch (...) { errors[i] = std::current_exception(); }
            }, window ? concurrency : 4u);
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (check) check();
                if (window && errors[i]) std::rethrow_exception(errors[i]);
                if (window && hits[i]) {
                    borrowed.push_back(observed.find(entries[i].path));
                    borrowed.push_back(observed.find(entries[i].sidecar));
                    parents.insert(entries[i].path.parent_path());
                }
                if (hits[i]) reuse(entries[i], *hits[i]);
                else process(entries[i]);
            }
            entries.clear();
        };
        for (const auto& entry : std::filesystem::recursive_directory_iterator(mount.second)) {
            if(check)check();
            if (!entry.is_regular_file() || entry.path().extension() == ".tmp") continue;
            if (window && !entry.is_symlink()) {
                const auto path = root / entry.path().lexically_relative(mount.second);
                observed.emplace(path, ObservedFile{entry.last_write_time(), entry.file_size()});
            }
            if (entry.path().extension() == ".azmeta") continue;
            const auto relative = entry.path().lexically_relative(mount.second).generic_u8string();
            const auto virtualPath = prefix + relative;
            if (relative.empty() || relative.find(':') != std::string::npos)
                throw std::runtime_error("Invalid virtual path: " + virtualPath);
            Entry pending{virtualPath, root / std::filesystem::u8path(relative), {}, std::nullopt};
            if (incremental) {
                entries.push_back(std::move(pending));
                if (!window && entries.size() == 128) flush();
                continue;
            }
            if (bulk && collect) {
                entries.push_back(std::move(pending));
                continue;
            }
            resolve(pending);
            if (collect) entries.push_back(std::move(pending));
            else process(pending);
        }
        if (bulk && !entries.empty()) {
            std::vector<std::exception_ptr> failures(entries.size() - firstInMount);
            inspectBatch(failures.size(), [&](std::size_t i) {
                try { resolve(entries[firstInMount+i]); }
                catch (...) { failures[i] = std::current_exception(); }
            }, concurrency);
            for (auto& error : failures) if (error) std::rethrow_exception(error);
        }
        if (incremental && !entries.empty()) flush();
    }
    if (entries.size() >= 64) {
        std::atomic<std::size_t> next{0};
        std::atomic<bool> failed{false};
        const auto publish = [&] {
            try {
                while (!failed.load(std::memory_order_relaxed)) {
                    const auto index = next.fetch_add(1, std::memory_order_relaxed);
                    if (index >= entries.size()) return;
                    auto& entry = entries[index];
                    if (!std::filesystem::exists(entry.sidecar))
                        entry.metadata = createAssetMetadata(entry.sidecar);
                }
            } catch (...) {
                failed.store(true, std::memory_order_relaxed);
                throw;
            }
        };
        std::vector<std::future<void>> publishers;
        for (unsigned worker = 0; worker < 4; ++worker)
            publishers.push_back(std::async(std::launch::async, publish));
        for (auto& publisher : publishers) publisher.get();
    }
    if (entries.size() >= 64) {
        std::vector<std::optional<PreparedSource>> prepared(entries.size());
        inspectBatch(entries.size(), [&](std::size_t index) {
            const auto& entry = entries[index];
            try {
                const auto extension = assetExtension(entry.path);
                // Retain only small metadata and fingerprints between preparation and publication.
                if (!entry.metadata && !readsDocument(extension)) {
                    prepared[index] = prepare(entry, extension,
                        std::filesystem::last_write_time(entry.path),std::filesystem::file_size(entry.path),true);
                }
            } catch (...) {
                // The owner retries in enumeration order with the normal error handling.
            }
        }, bulk ? concurrency : 4u);
        for (std::size_t index = 0; index < entries.size(); ++index)
            process(entries[index], prepared[index] ? &*prepared[index] : nullptr);
    } else {
        for (auto& entry : entries) process(entry);
    }
    for (auto& entry : candidate) {
        if(check)check();
        auto& record = entry.second;
        const auto& sourceState=sources.at(record.path);
        const auto& meta=sourceState.metadata;
        std::set<std::string> dependencies;
        const auto add = [&](const std::string& reference) {
            if (reference.empty() || reference.rfind("engine:/", 0) == 0) return;
            auto id = reference;
            if (reference.find(":/") != std::string::npos) {
                const auto found = paths.find(reference);
                if (found == paths.end()) throw std::runtime_error("Missing virtual asset dependency: " + reference);
                id = found->second;
            }
            if (!candidate.count(id)) throw std::runtime_error("Missing asset dependency: " + id);
            dependencies.insert(id);
        };
        for(const auto& dep:meta.value("dependencies",Json::array()))add(dep.get<std::string>());
        for(const auto& reference:sourceState.references)add(reference);
        record.dependencies.assign(dependencies.begin(), dependencies.end());
        if(meta.contains("importGeneration")) {
            record.importGeneration=GenerationManifest::fromJson(meta.at("importGeneration"));
            const auto& imported=*record.importGeneration;
            if(imported.inputHashes.empty()||imported.outputHashes.empty())throw std::runtime_error("Import provenance requires source and output fingerprints");
            if(imported.inputHashes!=imported.outputHashes) {
                bool supported=false;
                for(const auto& pair:assetFormatRegistry().formats()) {
                    const auto& format=pair.second;
                    if(format.transformsSource&&format.canRead&&imported.generatorId=="azure."+format.id+"-import"&&imported.generatorVersion==format.generatorVersion)
                        supported=true;
                }
                if(!supported)throw std::runtime_error("Unsupported asset conversion provenance");
            }
            const auto base=std::filesystem::weakly_canonical(record.path.parent_path());
            for(const auto& output:imported.outputHashes) {
                if(output.first.find(":/")!=std::string::npos) {
                    const auto found=paths.find(output.first);
                    if(found==paths.end()||generationHash(bytes(candidate.at(found->second).path,check))!=output.second)
                        throw std::runtime_error("Imported output hash is stale: "+output.first);
                    continue;
                }
                const auto relative=std::filesystem::u8path(output.first);
                const auto resolved=std::filesystem::weakly_canonical(base/relative);const auto inside=resolved.lexically_relative(base);
                if(relative.is_absolute()||relative.has_root_name()||inside.empty()||*inside.begin()==".."||generationHash(bytes(resolved,check))!=output.second)
                    throw std::runtime_error("Imported output hash is stale: "+output.first);
            }
            record.fingerprint=hash(std::to_string(record.fingerprint)+imported.fingerprint());
        }
        if(meta.contains("generation")) {
            record.generation=GenerationManifest::fromJson(meta.at("generation"));
            const auto& manifest=*record.generation;
            if(manifest.outputHashes.size()!=1||!manifest.outputHashes.count(record.virtualPath)||manifest.outputHashes.at(record.virtualPath)!=generationHash(bytes(record.path,check)))
                throw std::runtime_error("Generated output hash is stale: "+record.virtualPath);
            const auto verify=[&](const auto& hashes) { for(const auto& input:hashes) {
                add(input.first);const auto id=paths.count(input.first)?paths.at(input.first):input.first;
                const auto& source=candidate.at(id);
                if(generationHash(bytes(source.path,check))!=input.second)throw std::runtime_error("Generation input hash is stale: "+input.first);
            } };
            verify(manifest.inputHashes);verify(manifest.dependencyHashes);
            record.dependencies.assign(dependencies.begin(), dependencies.end());
            record.fingerprint=hash(std::to_string(record.fingerprint)+manifest.fingerprint());
        }
    }
    std::map<std::string, unsigned> state;
    const auto fingerprint = [&](const std::string& id, auto&& self) -> std::uint64_t {
        if (state[id] == 1) throw std::runtime_error("Asset dependency cycle: " + id);
        auto& record = candidate.at(id);
        if (state[id] == 2) return record.fingerprint;
        state[id] = 1;
        std::string key = std::to_string(record.fingerprint);
        for (const auto& dependency : record.dependencies) key += ":" + std::to_string(self(dependency, self));
        record.fingerprint = hash(key); state[id] = 2; return record.fingerprint;
    };
    std::vector<std::string> changed;
    std::vector<std::pair<std::filesystem::path, const AssetRecord*>> snapshots;
    const auto cacheDirectory = project_.file.parent_path() / ".azure/cache";
    for (auto& entry : candidate) {
        fingerprint(entry.first, fingerprint);
        const auto old = records_.find(entry.first);
        if (old != records_.end() && old->second.fingerprint == entry.second.fingerprint && old->second.path == entry.second.path) continue;
        changed.push_back(entry.first);
        if (retainSourceSnapshot(sources.at(entry.second.path).metadata))
            snapshots.emplace_back(cacheDirectory / entry.first / (std::to_string(entry.second.fingerprint) + ".azcache"), &entry.second);
    }
    // Cancellation belongs to the caller. Small and cancellable publications
    // retain the same owner-thread order and checks.
    const auto publishOne = [&](const auto& path, const AssetRecord& record) {
        const auto found = std::as_const(verified).find(record.id);
        cache(path, record, found == verified.end() ? nullptr : &found->second, bulk);
    };
    if (check || snapshots.size() < 64) {
        for (const auto& [path, record] : snapshots) {
            if (check) check();
            publishOne(path, *record);
        }
    } else {
        std::atomic<std::size_t> next{0};
        std::atomic<bool> failed{false};
        const auto publish = [&] {
            try {
                while (!failed.load(std::memory_order_relaxed)) {
                    const auto index = next.fetch_add(1, std::memory_order_relaxed);
                    if (index >= snapshots.size()) return;
                    const auto& [path, record] = snapshots[index];
                    publishOne(path, *record);
                }
            } catch (...) {
                failed.store(true, std::memory_order_relaxed);
                throw;
            }
        };
        std::vector<std::future<void>> publishers;
        for (unsigned worker = 0; worker < (bulk ? concurrency : 4u); ++worker)
            publishers.push_back(std::async(std::launch::async, publish));
        for (auto& publisher : publishers) publisher.get();
    }
    for (const auto& old : records_) if (!candidate.count(old.first)) changed.push_back(old.first);
    if(check)check();
    auto published = std::make_shared<const std::map<std::filesystem::path,SourceState>>(std::move(sources));
    if (!borrowed.empty()) {
        // The owner handles cancellation and reports the earliest stale file.
        // Fetch the live directory records once per parent, then compare
        // against the exact values observed during the scan in source order.
        std::map<std::filesystem::path, ObservedFile> latest;
        for (const auto& directory : parents) {
            if (std::filesystem::weakly_canonical(directory) != directory)
                throw std::runtime_error("Asset directory changed during refresh: " + directory.u8string());
            for (const auto& entry : std::filesystem::directory_iterator(directory)) {
                if (entry.is_regular_file() && !entry.is_symlink())
                    latest.emplace(entry.path(), ObservedFile{entry.last_write_time(), entry.file_size()});
            }
        }
        for (const auto& file : borrowed) {
            const auto actual = latest.find(file->first);
            if (actual == latest.end() || actual->second.time != file->second.time ||
                actual->second.size != file->second.size)
                throw std::runtime_error("Asset changed during refresh: " + file->first.u8string());
        }
    }
    records_.swap(candidate);
    sources_ = std::move(published);
    ++version_;
    return changed;
}
std::string AssetDatabase::idForPath(const std::string& path) const {
    for (const auto& entry : records_) if (entry.second.virtualPath == path) return entry.first;
    throw std::runtime_error("Unknown asset path: " + path);
}
std::filesystem::path AssetDatabase::resolve(const std::string& id) const {
    const auto found = records_.find(id);
    if (found == records_.end()) throw std::runtime_error("Unknown asset UUID: " + id);
    return found->second.path;
}
std::filesystem::path AssetDatabase::resolveReference(const std::string& reference) const {
    if (referenceResolver_) if (const auto resolved = referenceResolver_(reference)) {
        if (!std::filesystem::is_regular_file(*resolved)) throw std::runtime_error("Runtime asset reference missing: " + reference);
        return *resolved;
    }
    const auto result = reference.find(":/") == std::string::npos ? resolve(reference) : project_.resolve(reference);
    if (!std::filesystem::is_regular_file(result)) throw std::runtime_error("Asset reference missing: " + reference);
    return result;
}
std::optional<std::uint64_t> AssetDatabase::fingerprintForResolvedPath(const std::filesystem::path& path) const {
    const auto source = sources_->find(path);
    if (source == sources_->end()) return std::nullopt;
    // SourceState holds the base hash. The published record includes dependencies.
    return records_.at(source->second.id).fingerprint;
}
std::filesystem::path AssetDatabase::cacheFile(const std::string& id) const {
    return project_.file.parent_path() / ".azure/cache" / id / (std::to_string(records_.at(id).fingerprint) + ".azcache");
}
std::string AssetDatabase::readSource(const std::string& id) const {
    const auto& record = records_.at(id);
    if (!retainSourceSnapshot(sources_->at(record.path).metadata)) {
        auto source = bytes(record.path);
        if (hash(source) != record.contentHash)
            throw std::runtime_error("Live asset source changed; refresh required: " + record.virtualPath);
        return source;
    }
    const auto path = cacheFile(id);
    if (std::filesystem::exists(path)) {
        const auto data = cacheBytes(path);
        if(auto decoded=decodeAssetSourceCache(data,record.fingerprint,record.contentHash))return std::move(*decoded);
    }
    cache(path, record); return bytes(record.path);
}
void AssetDatabase::writePack(const std::filesystem::path& destination) const {
    if (std::filesystem::exists(destination) && !std::filesystem::is_empty(destination)) throw std::runtime_error("Asset pack destination must be empty");
    Json entries = Json::array();
    for (const auto& entry : records_) {
        const auto& record = entry.second;
        const auto separator = record.virtualPath.find(":/");
        const auto relative = record.virtualPath.substr(0, separator) + "/" + record.virtualPath.substr(separator + 2);
        const auto target=destination/std::filesystem::u8path(relative);
        write(target, readSource(record.id));
        auto targetMetadata=target;targetMetadata+=".azmeta";
        auto sourceMetadata=record.path;sourceMetadata+=".azmeta";
        write(targetMetadata, bytes(sourceMetadata));
        entries.push_back({{"id", record.id}, {"path", relative}, {"contentHash", record.contentHash}, {"dependencies", record.dependencies}});
        if(record.generation)entries.back()["generation"]=record.generation->toJson();
        if(record.importGeneration)entries.back()["importGeneration"]=record.importGeneration->toJson();
    }
    write(destination / "manifest.azurepack", Json{{"schemaVersion", 1}, {"assets", entries}}.dump(2));
}
std::filesystem::path AssetDatabase::resolvePack(const std::filesystem::path& directory, const std::string& id) {
    const auto document = Json::parse(bytes(directory / "manifest.azurepack"));
    if (!document.at("schemaVersion").is_number_integer() || document.at("schemaVersion") != 1) throw std::runtime_error("Unsupported asset pack version");
    for (const auto& entry : document.at("assets")) if (entry.at("id") == id) {
        const auto relative=std::filesystem::u8path(entry.at("path").get<std::string>());
        const auto base = std::filesystem::weakly_canonical(directory), result = std::filesystem::weakly_canonical(base / relative);
        const auto inside = result.lexically_relative(base);
        if (relative.is_absolute() || inside.empty() || *inside.begin() == ".." || hash(bytes(result)) != entry.at("contentHash").get<std::uint64_t>())
            throw std::runtime_error("Invalid asset pack entry");
        return result;
    }
    throw std::runtime_error("Asset absent from pack: " + id);
}
} // namespace azurerender
