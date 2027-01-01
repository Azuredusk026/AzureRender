#include "GraphDocument.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <utility>

namespace azurerender::material_graph {
void report(EditorSession& session,const std::exception& e,const std::string& asset) {
    StructuredDiagnostic d;
    d.source = "material-graph";
    d.document = session.context().documentId();
    d.message = e.what();
    d.asset = asset;
    d.code = "Compile";
    if (const auto* failure = dynamic_cast<const Failure*>(&e)) {
        d.code = failure->code;
        if (failure->node) d.path = "nodes/"+std::to_string(failure->node);
    }
    session.diagnostics().record(std::move(d));
}

void GraphDocument::open(EditorSession& session,const Json& args) {
    if (pending() && !args.value("discard",false))
        throw EditRejection("请先应用当前图，或明确放弃待编译的修改。");
    const bool create = args.value("create",false);
    auto source = Source::locate(session,args.at("asset").get<std::string>(),create);
    const auto graph = std::make_shared<const Graph>(create ? Graph::initial() : source.read());
    const auto program = Program::compile(*graph);
    const auto paths = imagePaths(session.context(),program);
    if (create) source.publish(session,*graph,program,evaluate(program,paths));
    if (job_.valid()) job_.wait();
    job_ = {};
    working_.reset();
    source_ = std::move(source);
    current_ = published_ = graph;
    positions_ = Json::object();
    publishedKey_ = program.key;
    ++revision_;
    ++openVersion_;
    error.clear();
    failed_ = false;
    session.edits().discardSessionHistory("material-graph");
    workspace_.update(session,source_.asset,program);
}

void GraphDocument::assign(Snapshot snapshot) {
    if (snapshot==current_) return;
    current_ = std::move(snapshot);
    ++revision_;
    due_ = Clock::now()+std::chrono::milliseconds(120);
    failed_ = false;
    error.clear();
}

void GraphDocument::validate(const EditorContext& c,const Graph& graph) const {
    imagePaths(c,Program::compile(graph));
}

void GraphDocument::change(const EditorContext& c,const std::string& action,const Json& args) {
    if (!current_) throw EditRejection("请先打开材质图。");
    if (args.contains("revision") && args.at("revision")!=revision_) throw EditRejection("图版本已变化。");
    if (action=="arrange") {
        auto next=positions_;
        const auto& points=args.at("positions");
        for (const auto& [key,point]:points.items()) {
            if (std::none_of(current_->nodes.begin(),current_->nodes.end(),
                [&](const auto& node){return std::to_string(node.id)==key;}))
                throw EditRejection("节点已移除。");
            next[key]=point;
        }
        if (next==positions_) throw EditRejection("布局未变化。");
        positions_=std::move(next);
        ++revision_;
        return;
    }
    auto graph = std::make_shared<const Graph>(current_->changed(action,args));
    // Validate synchronously. A rejected edge never enters the undo stack or
    // reaches the asynchronous bake queue.
    validate(c,*graph);
    if (action=="add" && args.contains("position"))
        positions_[std::to_string(current_->next)]=args.at("position");
    assign(std::move(graph));
    if (action=="remove") positions_.erase(std::to_string(args.at("node").get<Id>()));
    if (action=="remove-many")
        for (const auto& id:args.at("nodes")) positions_.erase(std::to_string(id.get<Id>()));
}

EditRegistry::Restore GraphDocument::checkpoint() {
    if (!current_) throw EditRejection("请先打开材质图。");
    return [this,snapshot=current_,asset=source_.asset,positions=positions_] {
        if (source_.asset!=asset) throw EditRejection("当前材质图已切换。");
        assign(snapshot);
        if (positions_!=positions) { positions_=positions; ++revision_; }
    };
}

void GraphDocument::publish(EditorSession& session,const Program& program,const Bake& baked) {
    source_.publish(session,*current_,program,baked);
    published_ = current_;
    publishedKey_ = program.key;
    error.clear();
    failed_ = false;
    workspace_.update(session,source_.asset,program);
}

void GraphDocument::save(EditorSession& session) {
    if (!current_) throw EditRejection("请先打开材质图。");
    if (job_.valid()) {
        job_.wait();
        job_ = {};
        working_.reset();
    }
    const auto program = Program::compile(*current_);
    publish(session,program,evaluate(program,imagePaths(session.context(),program)));
    session.edits().endContinuousEdit();
}

void GraphDocument::tick(EditorSession& session) {
    // Publishing advances the document version. Keep one undo entry even
    // when the user pauses for longer than the bake delay during a drag.
    if (std::exchange(editingField_,false)) return;
    if (session.playing() || session.building() || session.context().importing() || !current_) return;
    try {
        if (job_.valid()) {
            if (job_.wait_for(std::chrono::seconds(0))!=std::future_status::ready) return;
            if (working_==current_ && workingVersion_==session.context().assetBindingVersion() && pending()) {
                auto baked = job_.get();
                publish(session,program_,baked);
            } else job_ = {};
            working_.reset();
        }
        if (failed_ || !pending() || Clock::now()<due_) return;
        program_ = Program::compile(*current_);
        working_ = current_;
        workingVersion_ = session.context().assetBindingVersion();
        job_ = std::async(std::launch::async,[program=program_,paths=imagePaths(session.context(),program_)] {
            return evaluate(program,paths);
        });
    } catch (const std::exception& e) {
        failed_ = true;
        error = e.what();
        report(session,e,source_.asset);
    }
}

Json GraphDocument::describe(bool includeGraph) const {
    Json result{{"asset",source_.asset},{"path",source_.reference},{"revision",revision_},
        {"sourceAsset",source_.displayAsset()},{"sourcePath",source_.displayPath()},
        {"pending",pending()},{"program",publishedKey_},{"error",error},{"shaderProfile",workspace_.active()},
        {"shaderDiagnostic",workspace_.diagnostic()}};
    if (current_ && includeGraph) {
        result["graph"] = current_->encode();
        result["positions"] = positions_;
    }
    return result;
}
}
