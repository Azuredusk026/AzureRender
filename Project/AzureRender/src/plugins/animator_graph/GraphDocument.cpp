#include "GraphDocument.hpp"
#include "animation/LayerPathCache.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditTransaction.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "runtime/PresentationRuntime.hpp"
#include "ui/FileName.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>

namespace azurerender::animator_graph {
namespace fs = std::filesystem;
namespace {
constexpr std::size_t maxBytes = 32 * 1024 * 1024;
std::string read(const fs::path& path) {
    const auto bytes = fs::file_size(path);
    if (bytes > maxBytes) throw EditRejection("动画图大小超过 32 MiB");
    std::ifstream input(path,std::ios::binary);
    std::string result(static_cast<std::size_t>(bytes),'\0');
    if (!input.read(result.data(),static_cast<std::streamsize>(bytes)) || input.peek() != EOF)
        throw EditRejection("读取动画图失败，请检查文件是否正在写入");
    return result;
}

std::string mounted(const EditorContext& context,const fs::path& file) {
    for (const auto& [name,root] : context.project().mounts) {
        std::error_code ec;
        const auto folder=fs::canonical(root,ec);
        if (ec) continue;
        const auto relative=file.lexically_relative(folder);
        if (relative.empty() || relative.is_absolute() || *relative.begin()=="..") continue;
        return name+":/"+relative.generic_u8string();
    }
    throw EditRejection("动画图须位于本工程的挂载目录");
}

std::string extension(const fs::path& file) {
    auto result=file.extension().u8string();
    std::transform(result.begin(),result.end(),result.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return result;
}

fs::path resolve(const EditorContext& context, const std::string& reference) {
    const auto input = fs::u8path(reference);
    const auto file = fs::weakly_canonical(input.is_absolute() ? input :
        reference.find(":/") != std::string::npos ? context.project().resolve(reference) :
        context.assets().resolveReference(reference));
    if (extension(file) != ".azureanim" && extension(file) != ".json")
        throw EditRejection("请选择 .azureanim 或 .json 动画图");
    mounted(context,file);
    return file;
}

fs::path runtimeCopy(fs::path file) { return file += ".json"; }

Json parseSource(const std::string& bytes) {
    // Reject ambiguous sources before normal JSON object parsing can lose a key.
    std::vector<std::set<std::string>> objects;
    return Json::parse(bytes, [&](int, Json::parse_event_t event, Json& value) {
        using E = Json::parse_event_t;
        if (event == E::object_start) objects.emplace_back();
        if (event == E::key && !objects.back().insert(value.get<std::string>()).second)
            throw EditRejection("动画图中有重复字段");
        if (event == E::object_end) objects.pop_back();
        return true;
    });
}

// The animation component accepts .json only. Follow a generated runtime
// companion back to its controller, leaving unrelated JSON assets alone.
fs::path controllerFile(const EditorContext& context, fs::path file) {
    if (extension(file)==".json" && extension(file.stem())==".azureanim" &&
        fs::is_regular_file(file) && parseSource(read(file)).value("editorRuntimeCopy",false))
        return resolve(context,file.replace_extension().u8string());
    return file;
}

void checkState(const Json& data, const std::string& binding) {
    if (binding.empty()) return;
    const auto& states = data.at("states");
    if (std::none_of(states.begin(), states.end(), [&](const Json& s) {return s.at("name") == binding;}))
        throw EditRejection("场景动画器正在引用状态 " + binding + "，请先更改组件的起始状态");
}

std::shared_ptr<LoadedAsset> loadModel(const EditorContext& context, const std::string& resource) {
    if (resource.empty()) return {};
    for (const auto& row : context.resourceStatuses()) if (row.id == resource && row.exists) {
        auto model = std::make_shared<LoadedAsset>(loadGltfAsset(row.path.u8string()));
        // Preview needs skeleton channels and morph layout, never GPU payloads.
        decltype(model->vertices){}.swap(model->vertices);
        decltype(model->indices){}.swap(model->indices);
        decltype(model->materials){}.swap(model->materials);
        decltype(model->primitives){}.swap(model->primitives);
        decltype(model->texcoord1){}.swap(model->texcoord1);
        for (auto& range : model->morphRanges)
            for (auto& target : range.targets) {
                decltype(target.positions){}.swap(target.positions);
                decltype(target.normals){}.swap(target.normals);
                decltype(target.tangents){}.swap(target.tangents);
            }
        return model;
    }
    throw EditRejection("场景动画器引用的模型不可用");
}
}

std::vector<std::string> GraphDocument::assetChoices() const {
    std::set<std::string> options;
    if (!context_.isProject()) return {};
    // JSON is shared by many asset types. Only offer known controllers.
    for (const auto& [id,record] : context_.assets().records())
        if (extension(record.path)==".azureanim") options.insert(record.virtualPath);
    for (const auto& node : context_.scene().nodes) {
        const auto data=context_.componentData(node.id,"azure.animator");
        if (!data.is_object() || data.value("asset","").empty()) continue;
        try { options.insert(selectedFile(resolve(context_,data.at("asset")))); }
        catch (const std::exception&) { continue; }
    }
    if (saved_) options.insert(mounted(context_,file_));
    return {options.begin(),options.end()};
}

std::string GraphDocument::selectedFile(const fs::path& file) const {
    if (!context_.isProject() || !fs::is_regular_file(file)) throw EditRejection("请选择已有的工程动画图");
    return mounted(context_,controllerFile(context_,resolve(context_,file.u8string())));
}

std::string GraphDocument::unusedFile(const fs::path& directory,bool copy) const {
    if (!context_.isProject() || context_.project().mounts.empty()) throw EditRejection("请先打开工程");
    const auto& roots=context_.project().mounts;
    const auto& preferred=roots.count("assets") ? roots.at("assets") : roots.begin()->second;
    const auto folder=fs::canonical(directory.empty() ? preferred : directory);
    if (!fs::is_directory(folder)) throw EditRejection("请选择工程中的文件夹");
    for (unsigned n=1;n<=10000;++n) {
        const auto suffix=n==1 ? std::string{} : "-"+std::to_string(n);
        const auto file=folder/("Motion"+suffix+(copy ? ".json" : ".azureanim"));
        const auto reference=mounted(context_,file);
        if (!asset_creation::occupied(file) && (copy || !asset_creation::occupied(runtimeCopy(file))) &&
            file!=file_) return reference;
    }
    throw EditRejection("目录中的同名动画图过多，请选择其他目录");
}

std::string GraphDocument::node() const {
    if (node_.empty()) return {};
    const auto component=context_.componentData(node_,"azure.animator");
    return component.is_object() && component.value("asset","")==binding_ ? node_ : std::string{};
}

Json GraphDocument::create(EditorSession& session, EditorContext& context, const std::string& destination,
                           const std::string& node) {
    const auto slash=destination.rfind('/');
    if (slash==std::string::npos || !ui::safeFileName(destination.substr(slash+1),".azureanim") ||
        destination.find("/./")!=std::string::npos || destination.find("//")!=std::string::npos)
        throw EditRejection("资源路径无效。");
    if (const auto* reason=asset_creation::unavailable(session,destination.substr(0,slash+1)))
        throw EditRejection(reason);
    const auto path=context.project().resolve(destination);
    if (asset_creation::occupied(path))
        throw EditRejection("请选择新的 .azureanim 文件。");
    GraphDocument draft(context);
    draft.open({{"asset",destination},{"create",true}});
    return draft.publishController(session,node);
}

bool GraphDocument::canAttach() const {
    return saved_ && extension(file_)==".azureanim" && node().empty();
}

Json GraphDocument::attach(EditorSession& session,const std::string& target) {
    if (target.empty() || !canAttach() || dirty())
        throw EditRejection("请先保存未绑定的控制器并选择场景对象。");
    if (const auto* reason=asset_creation::unavailable(session,assetPath_.substr(0,assetPath_.rfind('/')+1)))
        throw EditRejection(reason);
    // The draft owns any provisional pairing marker until both the component
    // and its runtime resource pass validation.
    GraphDocument draft(context_);
    draft.open({{"asset",assetPath_}});
    if (draft.file_!=file_ || draft.bytes_!=bytes_ || !draft.node().empty())
        throw EditRejection("控制器或绑定已变化，请重新打开。");
    auto result=draft.publishController(session,target);
    open({{"node",target}});
    session.edits().discardSessionHistory("animator-graph");
    return result;
}

Json GraphDocument::publishController(EditorSession& session,const std::string& node) {
    if (!node.empty()) {
        const auto* selected=context_.selectedNode();
        if (!selected || selected->id!=node) throw EditRejection("场景选择已变化。");
        const auto model=loadModel(context_,selected->resourceId);
        if (!model || model->animations.empty()) {
            if (saved_) throw EditRejection("请选择带动画片段的模型。");
        } else {
            if (saved_) static_cast<void>(GraphPreview(*data_,model.get()));
            if (runtimeFile_.empty()) {
                runtimeFile_=runtimeCopy(file_);
                if (asset_creation::occupied(runtimeFile_)) throw EditRejection("运行时动画图文件名已占用。");
                auto linked=std::make_shared<Json>(*data_);
                (*linked)["editorRuntimeCopy"]=true;
                data_=std::move(linked);
            }
        }
    }
    session.contentDirectories().cancelRefresh();
    Json result;
    const auto bind=[&](const std::string&) {
        if (node.empty()) result["asset"]=asset_creation::indexSource(context_,assetPath_);
        else {
            // Adding and assigning the component share one scene undo entry.
            EditTransaction transaction(context_);
            auto& candidate=transaction.candidate();
            result["asset"]=asset_creation::indexSource(candidate,assetPath_);
            if (!candidate.componentData(node,"azure.animator").is_object())
                candidate.addGameplayComponent("azure.animator");
            if (!runtimeFile_.empty()) {
                const auto runtime=assetPath_+".json";
                candidate.setComponentFields("azure.animator",{{"asset",runtime},{"state",data_->at("initial")}});
                result["runtimeAsset"]=runtime;
                result["node"]=node;
            }
            transaction.commit({});
        }
    };
    if (dirty()) publish({},bind);
    else bind(bytes_);
    session.contentDirectories().reset();
    return result;
}

void GraphDocument::open(const Json& args) {
    if (!context_.isProject()) throw EditRejection("请先打开工程");
    if (dirty() && !args.value("discard",false)) throw EditRejection("动画图尚未保存，请先保存或明确放弃修改");
    const bool create = args.value("create",false);
    std::string reference = args.value("asset",""), node = args.value("node","");
    std::string resource, bound, binding;
    fs::path file;
    if (!reference.empty()) {
        file = resolve(context_,reference);
        const auto source=controllerFile(context_,file);
        if (source!=file) reference=mounted(context_,source);
        file=source;
    }
    if (!create) {
        for (const auto& item : context_.scene().nodes) {
            if (!node.empty() && node != item.id) continue;
            const auto component = context_.componentData(item.id,"azure.animator");
            if (!component.is_object()) continue;
            if (component.value("asset","").empty()) {
                if (!node.empty() && reference.empty()) {
                    // The Inspector can also focus Animator before a controller is assigned.
                    data_.reset(); saved_.reset(); model_.reset(); preview_.reset();
                    paths_.clear(); reference_.clear(); assetPath_.clear(); node_.clear(); binding_.clear();
                    file_.clear(); runtimeFile_.clear(); bytes_.clear(); error.clear();
                    positions_=Json::object(); view=Json::object();
                    ++revision_;
                    return;
                }
                continue;
            }
            const auto current = component.at("asset").get<std::string>();
            if (!file.empty() && reference != current) {
                try { if (controllerFile(context_,resolve(context_,current)) != file) continue; }
                catch (const std::exception&) { continue; }
            }
            node = item.id;
            binding = current;
            const auto runtime=resolve(context_,current);
            file=controllerFile(context_,runtime);
            reference = file==runtime ? current : mounted(context_,file);
            resource = item.resourceId;
            bound = component.value("state","");
            break;
        }
        if (!node.empty() && bound.empty()) throw EditRejection("节点没有匹配的动画器");
    }
    if (file.empty()) throw EditRejection("请选择工程动画图或带动画器的场景节点");
    if (create && (!node.empty() || !ui::safeFileName(file.filename().u8string(),".azureanim") || asset_creation::occupied(file) ||
                   !fs::is_directory(file.parent_path())))
        throw EditRejection("请为新图选择已有目录中的新 .azureanim 文件");
    auto bytes = create ? std::string{} : read(file);
    auto data = std::make_shared<Json>(create ? simpleGraph("Idle",0) : parseSource(bytes));
    if (create) (*data)["parameters"] = Json::array();
    fs::path runtime;
    if (extension(file)==".azureanim" && data->value("editorRuntimeCopy",false)) {
        runtime=runtimeCopy(file);
        if (!fs::is_regular_file(fs::symlink_status(runtime)) || read(runtime)!=bytes)
            throw EditRejection("运行时动画图与控制器不一致，请核对同目录的 .azureanim.json 文件。");
    }
    checkState(*data,bound);
    auto model = loadModel(context_,resource);
    auto preview = std::make_unique<GraphPreview>(*data,model.get());
    auto paths = model ? animationLayerPaths(*model) : std::vector<std::string>{};
    assetPath_ = mounted(context_,file);
    file_ = std::move(file);
    runtimeFile_ = std::move(runtime);
    reference_ = std::move(reference);
    node_ = std::move(node);
    binding_ = std::move(binding);
    bytes_ = std::move(bytes);
    data_ = std::move(data);
    saved_ = create ? nullptr : data_;
    model_ = std::move(model);
    paths_ = std::move(paths);
    preview_ = std::move(preview);
    ++revision_;
    view = Json::object();
    positions_=Json::object();
    error.clear();
}

void GraphDocument::save(const std::string& copy) {
    publish(copy,[&](const std::string& bytes) {
        auto candidate=context_.assets();
        candidate.refresh();
        const auto verify=[&](const fs::path& path) {
            const auto id=candidate.idForPath(mounted(context_,path));
            if (candidate.readSource(id)!=bytes) throw EditRejection("动画图索引与写入内容不一致。");
        };
        verify(copy.empty() ? file_ : resolve(context_,copy));
        if (copy.empty() && !runtimeFile_.empty()) verify(runtimeFile_);
        context_.assets()=std::move(candidate);
    });
}

void GraphDocument::publish(const std::string& copy, const std::function<void(const std::string&)>& index) {
    if (!data_) throw EditRejection("尚未打开动画图");
    const auto& ref = copy.empty() ? reference_ : copy;
    const auto target = copy.empty() ? file_ : resolve(context_,copy);
    if (!copy.empty() && !ui::safeFileName(target.filename().u8string())) throw EditRejection("资源路径无效。");
    const bool replace = copy.empty() && saved_;
    const bool paired = copy.empty() && !runtimeFile_.empty();
    const bool replaceRuntime = paired && replace && saved_->value("editorRuntimeCopy",false);
    const auto validate = [&] {
        const auto changed = [&](const fs::path& path,bool existing) {
            return existing ? !fs::is_regular_file(fs::symlink_status(path)) || read(path)!=bytes_ :
                              asset_creation::occupied(path);
        };
        if (resolve(context_,ref)!=target || changed(target,replace) || (paired && changed(runtimeFile_,replaceRuntime)))
            throw EditRejection("磁盘上的动画图已变化，请先核对文件");
    };
    validate();
    if (!dirty() && copy.empty()) return;
    // Apply only the edited paths to the ordered source, including extension fields.
    using Ordered = nlohmann::ordered_json;
    auto output = saved_ ? Ordered::parse(bytes_).patch(Ordered::parse(Json::diff(*saved_,*data_).dump())) :
                           Ordered::parse(data_->dump());
    // An exported controller is independent of the original scene binding.
    const bool standalone=!copy.empty() && !runtimeFile_.empty();
    if (standalone) output.erase("editorRuntimeCopy");
    auto bytes = dirty() || standalone ? output.dump(2)+"\n" : bytes_;
    if (bytes.size()>maxBytes) throw EditRejection("动画图大小超过 32 MiB");
    auto verified=parseSource(bytes);
    if (standalone) verified["editorRuntimeCopy"]=true;
    if (verified != *data_)
        throw EditRejection("动画图写回核对失败");
    const auto stage = target.parent_path()/(".animator-"+newDocumentIdentity());
    if (!fs::create_directory(stage)) throw EditRejection("不能建立动画图暂存目录");
    const auto temporary=stage/"payload.tmp", companion=stage/"runtime.tmp";
    const auto previous=stage/"previous.tmp", previousRuntime=stage/"previous-runtime.tmp";
    std::error_code ec;
    const auto cleanup=[&] {
        fs::remove(temporary,ec);
        fs::remove(companion,ec);
        fs::remove(previous,ec);
        fs::remove(previousRuntime,ec);
        fs::remove(stage,ec);
    };
    bool published=false, publishedRuntime=false;
    try {
        std::ofstream out(temporary,std::ios::binary);
        out.exceptions(std::ios::badbit|std::ios::failbit);
        out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        out.close();
        if (replace) fs::create_hard_link(target,previous);
        if (paired) {
            fs::copy_file(temporary,companion);
            if (replaceRuntime) fs::create_hard_link(runtimeFile_,previousRuntime);
        }
        validate();
        if (replace) fs::rename(temporary,target);
        else fs::create_hard_link(temporary,target);
        published=true;
        if (paired) {
            if (replaceRuntime) fs::rename(companion,runtimeFile_);
            else fs::create_hard_link(companion,runtimeFile_);
            publishedRuntime=true;
        }
        index(bytes);
    } catch (...) {
        const auto restore=[&](const fs::path& path,const fs::path& backup,bool existing) {
            if (!fs::is_regular_file(fs::symlink_status(path)) || read(path)!=bytes) return false;
            if (existing) fs::rename(backup,path,ec);
            else if (fs::remove(path,ec)) {
                auto meta=path;
                meta+=".azmeta";
                fs::remove(meta,ec);
            }
            return !ec;
        };
        const bool sourceOk=!published || restore(target,previous,replace);
        const bool runtimeOk=!publishedRuntime || restore(runtimeFile_,previousRuntime,replaceRuntime);
        if (!sourceOk || !runtimeOk)
            throw EditRejection("动画图回滚失败，请保留并核对暂存目录 "+stage.u8string());
        cleanup();
        throw;
    }
    cleanup();
    if (copy.empty()) {
        bytes_.swap(bytes);
        saved_ = data_;
    }
    error.clear();
}

void GraphDocument::assign(std::shared_ptr<const Json> graph) {
    if (graph == data_) return;
    if (!node().empty()) checkState(*graph,context_.componentData(node_,"azure.animator").value("state",""));
    auto candidate = std::make_unique<GraphPreview>(*graph,model_.get());
    data_ = std::move(graph);
    preview_ = std::move(candidate);
    ++revision_;
    error.clear();
}

namespace {
std::string layoutKey(const Json& root,std::size_t layer) {
    return layer ? "layer/"+layerName(root,layer) : "base";
}
}

const Json& GraphDocument::positions(std::size_t layer) const {
    static const auto empty=Json::object();
    const auto it=positions_.find(layoutKey(*data_,layer));
    return it==positions_.end() ? empty : *it;
}

void GraphDocument::edit(const std::string& action, const Json& args) {
    if (!data_) throw EditRejection("尚未打开动画图");
    if (args.contains("revision") && args.at("revision") != revision_) throw EditRejection("动画图已变化");
    const auto layer=args.value("layer",std::size_t{0});
    if (action=="arrange") {
        const auto& states=graphAt(*data_,layer).at("states");
        auto next=positions(layer);
        std::set<std::size_t> seen;
        for (const auto& point:args.at("positions")) {
            const auto id=point.at("node").get<std::size_t>();
            if (id>=states.size()+2 || !seen.insert(id).second) throw EditRejection("节点已变化或位置重复");
            next[std::to_string(id)]={point.at("x"),point.at("y")};
        }
        if (next==positions(layer)) throw EditRejection("布局未变化");
        positions_[layoutKey(*data_,layer)]=std::move(next);
        ++revision_;
        return;
    }
    auto candidate = std::make_shared<Json>(*data_);
    applyGraphEdit(*candidate,action,args);
    if (*candidate == *data_) throw EditRejection("动画图没有变化");
    auto positions=positions_;
    if (action=="state.add" && args.contains("position")) {
        const auto id=graphAt(*data_,layer).at("states").size()+2;
        positions[layoutKey(*data_,layer)][std::to_string(id)]=args.at("position");
    }
    if (action=="layer.remove" || action=="layer.patch" || action=="state.remove" || action=="state.remove-many") {
        const auto key=layoutKey(*data_,layer);
        if (positions.contains(key)) {
            auto old=std::move(positions.at(key));
            positions.erase(key);
            if (action=="layer.patch") positions[layoutKey(*candidate,layer)]=std::move(old);
            if (action=="state.remove" || action=="state.remove-many") {
                std::vector<std::size_t> removed;
                if (action=="state.remove") removed.push_back(args.at("index").get<std::size_t>()+2);
                else for (const auto& index:args.at("indices")) removed.push_back(index.get<std::size_t>()+2);
                std::sort(removed.begin(),removed.end());
                for (const auto& [id,p]:old.items()) {
                    const auto index=std::stoul(id);
                    const auto it=std::lower_bound(removed.begin(),removed.end(),index);
                    if (it==removed.end() || *it!=index)
                        positions[key][std::to_string(index-static_cast<std::size_t>(it-removed.begin()))]=p;
                }
            }
        }
    }
    assign(std::move(candidate));
    positions_=std::move(positions);
}

EditRegistry::Restore GraphDocument::checkpoint() {
    if (!data_) throw EditRejection("尚未打开动画图");
    return [this,graph=data_,path=file_,positions=positions_] {
        if (path != file_) throw EditRejection("动画图已切换");
        assign(graph);
        if (positions_!=positions) {positions_=positions; ++revision_;}
    };
}

void GraphDocument::playback(const Json& args) {
    if (!preview_) throw EditRejection("尚未打开动画图");
    const auto command = args.at("action").get<std::string>();
    if (command == "reset") preview_ = std::make_unique<GraphPreview>(*data_,model_.get());
    else if (command == "play") preview_->running = true;
    else if (command == "pause") preview_->running = false;
    else if (command == "step") {
        preview_->advance(args.value("seconds",1./60),model_.get());
        preview_->running = false;
    } else throw EditRejection("未知播放操作");
}

void GraphDocument::inputs(EditorSession& session, const Json& values) {
    if (!preview_) throw EditRejection("尚未打开动画图");
    if (!session.playing()) { preview_->setInputs(values); return; }
    auto* runtime = session.runtime();
    auto* presentation = session.presentation();
    if (!runtime || !presentation || node().empty() || dirty()) throw EditRejection("需要已保存并绑定的播放图");
    const auto entity = runtime->entity(node_);
    const auto* animator = runtime->world().tryGet<game::Animator>(entity);
    if (!animator || animator->asset != binding_) throw EditRejection("播放对象已变化");
    presentation->setAnimationParameters(entity,values);
}

void GraphDocument::tick(EditorSession& session, double delta) {
    if (!preview_) return;
    try {
        preview_->observePlay(session,session.playing() ? node() : std::string{},binding_);
        if (preview_->running && !session.playing())
            preview_->advance(std::clamp(delta,0.,.1),model_.get());
    } catch (const std::exception& failure) {
        error = failure.what();
        preview_->running = false;
    }
}

Json GraphDocument::describe(bool detail) const {
    if (!data_) return {{"opened",false},{"error",error}};
    Json clocks = Json::array();
    for (const auto& layer : preview_->clocks())
        clocks.push_back({{"state",layer.state},{"time",layer.time},{"blend",layer.blend},{"weight",layer.weight}});
    Json result{{"opened",true},{"asset",reference_},{"node",node()},{"revision",revision_},{"dirty",dirty()},
                {"layers",layerCount(*data_)},{"running",preview_->running},{"live",preview_->live},
                {"clocks",std::move(clocks)},{"joints",model_ ? model_->jointNodes.size() : 0},
                {"clips",model_ ? model_->animations.size() : 0},{"sampledNodes",preview_->pose().size()},{"error",error}};
    result["view"] = view;
    if (detail) {
        result["graph"] = *data_;
        result["positions"] = positions_;
        result["inputs"] = preview_->values();
        result["paths"] = paths_;
        if (model_ && !model_->jointNodes.empty()) result["jointMatrix"] = preview_->pose().at(model_->jointNodes.front());
    }
    return result;
}
}
