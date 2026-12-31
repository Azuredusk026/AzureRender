#include "ProjectOpenService.hpp"
#include "ProjectTemplateCatalog.hpp"
#include "ProjectMessages.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "runtime/Level.hpp"
#include <fstream>
namespace azurerender {
ProjectOpenService::ProjectOpenService(std::filesystem::path history):history_(std::move(history)) {
    try {
        if(!std::filesystem::exists(history_))return;
        if(std::filesystem::file_size(history_)>65536)throw std::runtime_error("Recent project budget exceeded");
        std::ifstream input(history_);nlohmann::json document;input>>document;
        if(document.at("schemaVersion")!=1||!document.at("projects").is_array()||document.at("projects").size()>16)
            throw std::runtime_error("Invalid project history");
        for(const auto& record:document.at("projects")) {
            record.at("path").get<std::string>();record.at("name").get<std::string>();record.at("id").get<std::string>();
        }
        records_=document.at("projects");
    }catch(const std::exception&){records_=nlohmann::json::array();}
}
nlohmann::json ProjectOpenService::templates() {
    return ProjectTemplateCatalog::current().describe();
}
std::shared_ptr<EditorContext> ProjectOpenService::open(const std::filesystem::path& path) const {
    if(path.extension()!=".azureproject")throw std::invalid_argument("Select a .azureproject document");
    return EditorContext::openProject(path);
}
std::shared_ptr<EditorContext> ProjectOpenService::create(const std::string& templateId,
    const std::filesystem::path& destination,const std::string& name,const std::function<bool()>& cancelled) {
    if(destination.empty()||name.empty()||name.size()>1024)throw std::invalid_argument("Project destination and name are required");
    const auto target=std::filesystem::absolute(destination).lexically_normal();
    if(std::filesystem::exists(target))throw std::invalid_argument("Project destination already exists");
    const auto temporary=target.parent_path()/(".azure-project-"+newDocumentIdentity());
    try {
        if(cancelled&&cancelled())throw std::runtime_error("Project creation cancelled");
        // The legacy command-only generators stay separate from the creation catalog.
        if (templateId == "scene") {
            Project::create(temporary,name);
            const auto context=open(temporary/"project.azureproject");
            auto document=context->levelDocument();document["schemaVersion"]=1;
            document["sceneType"]="sample";
            Level::parse(document,context->assets()).save(temporary/"assets/startup.azurelevel");
            nlohmann::json project;
            {std::ifstream input(temporary/"project.azureproject");input>>project;}
            project["startupScene"]="assets:/startup.azurelevel";
            {std::ofstream output(temporary/"project.azureproject");output<<project.dump(2)<<'\n';output.flush();
                if(!output)throw std::runtime_error("Cannot write scene template project");}
            std::filesystem::remove(temporary/"assets/startup.azscene");
            std::filesystem::remove(temporary/"assets/startup.azscene.azmeta");
        } else if (templateId == "game") {
            application::createGameProject(temporary, name);
        } else {
            const auto& entry = ProjectTemplateCatalog::current().require(templateId);
            Project::createFromTemplate(temporary, name, entry.directory);
            // Match the optional delivery files accepted by the game builder.
            // Never inherit a template's authoring notes, caches or test harness.
            namespace fs = std::filesystem;
            for (const auto* nameInTemplate : {"config/engine-settings.json", "GAME-GUIDE.md", "QUALITY.json"}) {
                const auto file = entry.directory / nameInTemplate;
                const auto type = fs::symlink_status(file);
                if (!fs::exists(type)) continue;
                if (!fs::is_regular_file(type) || fs::canonical(file) != file)
                    throw std::invalid_argument(std::string("Project template needs a local file: ") + nameInTemplate);
                const auto copy = temporary / nameInTemplate;
                fs::create_directories(copy.parent_path());
                fs::copy_file(file, copy);
            }
        }
        static_cast<void>(open(temporary/"project.azureproject"));
        if(cancelled&&cancelled())throw std::runtime_error("Project creation cancelled");
        std::filesystem::rename(temporary,target);
    }catch(...){std::filesystem::remove_all(temporary);throw;}
    return open(target/"project.azureproject");
}
void ProjectOpenService::remember(const Project& project) {
    auto candidate=nlohmann::json::array();
    candidate.push_back({{"id",project.id},{"name",project.name},{"path",project.file.u8string()}});
    for(const auto& record:records_)if(record.at("path")!=project.file.u8string()&&record.at("id")!=project.id&&candidate.size()<16)candidate.push_back(record);
    persist(std::move(candidate));
}
void ProjectOpenService::forget(const std::string& path){
    auto candidate=nlohmann::json::array();
    for(const auto& record:records_)if(record.at("path")!=path)candidate.push_back(record);
    persist(std::move(candidate));
}
std::size_t ProjectOpenService::clearUnavailable() {
    // Recheck immediately before removing records. A user can restore a missing
    // directory while the Project Center is open.
    const auto checked = recent();
    auto kept = nlohmann::json::array();
    for (std::size_t i = 0; i < checked.size(); ++i)
        if (checked[i].at("available").get<bool>()) kept.push_back(records_[i]);
    const auto count = records_.size() - kept.size();
    if (count) persist(std::move(kept));
    return count;
}
void ProjectOpenService::persist(nlohmann::json candidate){
    std::filesystem::create_directories(history_.parent_path());
    const auto pending=history_.parent_path()/("recent-"+newDocumentIdentity()+".pending");
    try {
        {std::ofstream output(pending);output<<nlohmann::json{{"schemaVersion",1},{"projects",candidate}}.dump(2);output.flush();
            if(!output)throw std::runtime_error("Cannot persist recent projects");}
        std::filesystem::copy_file(pending,history_,std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(pending);records_=std::move(candidate);
    }catch(...){std::filesystem::remove(pending);throw;}
}
nlohmann::json ProjectOpenService::recent() const {
    auto result=records_;
    for(auto& record:result){
        try{static_cast<void>(Project::load(std::filesystem::u8path(record.at("path").get<std::string>())));record["available"]=true;}
        catch(const std::exception& error){record["available"]=false;record["diagnostic"]=projectMessage(error.what());}
    }
    return result;
}
}
