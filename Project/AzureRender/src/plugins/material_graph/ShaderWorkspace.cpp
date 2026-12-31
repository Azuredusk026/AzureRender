#include "GraphDocument.hpp"
#include "GraphFiles.hpp"
#include "editor/EditorSession.hpp"
#include <set>

namespace azurerender::material_graph {
namespace {
constexpr auto baseline = "// Azure Material Graph 1\n";
fs::path workspaceFile(const EditorContext& c) {
    const auto root = c.project().file.parent_path();
    const auto cache = fs::path(".azure")/"material-graph";
    if (!fs::exists(root/cache/"reload.json")) return {};
    const auto config = Json::parse(files::read(files::child(root,cache/"reload.json")));
    const auto id = config.at("sourceRoot").get<std::string>();
    if (id.size()!=24 || id.substr(0,8)!="sources-" || id.find_first_not_of("0123456789abcdef",8)!=id.npos)
        throw EditRejection("请重新生成工程材质图着色器配置。");
    const auto file = files::child(root,cache/id/"graph_inputs.glsl");
    files::check(file,baseline);
    return file;
}
}

// Run once after project activation. Only reconstruct code from verified
// graph nodes. Never load arbitrary shader text from the authoring directory.
void ShaderWorkspace::restore(EditorSession& session) {
    if (started_ || !session.developerServices().report) return;
    started_ = true;
    try {
        if (!session.developerServices().report().value("shaderAvailable",false)) return;
        const auto& c = session.context();
        file_ = workspaceFile(c);
        if (!active()) return;
        last_ = baseline;
        const auto dir = files::child(c.project().file.parent_path(),"MaterialGraphs");
        if (!fs::is_directory(dir)) return;
        Hooks hooks;
        std::set<std::string> assets;
        for (const auto& entry:fs::directory_iterator(dir)) {
            if (entry.path().extension()!=".azmatgraph") continue;
            const auto id = entry.path().stem().u8string();
            if (c.assets().records().count(id)) assets.insert(id);
        }
        for (const auto& id:assets) {
            try {
                const auto source = Source::locate(session,id,false);
                const auto p = Program::compile(source.read());
                if (!p.varying) continue;
                if (hooks.size()>=16) {
                    report(session,Failure("Budget",0,"已恢复 16 个动态材质，其余材质显示参考姿态。"),id);
                    break;
                }
                hooks[id]=p.hook();
            } catch (const std::exception& e) { report(session,e,id); }
        }
        install(std::move(hooks));
    } catch (const std::exception& e) {
        diagnostic_ = e.what();
        report(session,Failure("ShaderProfile",0,diagnostic_));
    }
}

ShaderWorkspace::~ShaderWorkspace() {
    if (hooks_.empty() || last_==baseline) return;
    try {
        files::check(file_,last_);
        files::replace(file_,baseline);
    } catch (...) {}
}

void ShaderWorkspace::update(EditorSession& session,const std::string& asset,const Program& p) {
    restore(session);
    if (!active()) return;
    try {
        auto list = hooks_;
        if (p.varying) list[asset]=p.hook();
        else list.erase(asset);
        install(std::move(list));
        diagnostic_.clear();
    } catch (const std::exception& e) {
        // A private preview failure does not roll back a valid material save.
        diagnostic_ = e.what();
        report(session,Failure("ShaderProfile",0,diagnostic_),asset);
    }
}

void ShaderWorkspace::install(Hooks list) {
    std::string candidate = baseline;
    std::set<std::string> emitted;
    for (const auto& [id,hook]:list)
        if (emitted.insert(hook).second) candidate+=hook;
    if (candidate.size()>512*1024 || list.size()>16)
        throw EditRejection("实时预览最多同时加载 16 个动态材质，代码上限 512 KiB。");
    files::check(file_,last_);
    if (candidate!=last_) {
        // The host watches this private source. Its transactional compiler
        // owns cancellation, validation and replacement of both view types.
        files::replace(file_,candidate);
        last_=std::move(candidate);
    }
    hooks_=std::move(list);
}
}
