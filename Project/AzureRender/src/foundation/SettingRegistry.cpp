#include "SettingRegistry.hpp"
#include <cmath>
#include <fstream>
#include <stdexcept>
namespace azurerender {
namespace {
// A complete project layer may carry standalone startup values as well as
// preset members. Individual restart edits are still limited to presets.
bool projectStartup(const SettingDescriptor& field) noexcept {
    return field.startupOnly && field.persistent && !field.readOnly;
}
std::size_t index(SettingSource source) {
    const auto value=static_cast<std::size_t>(source);
    if(value>=6)throw std::invalid_argument("Unknown setting source");
    return value;
}
std::pair<const nlohmann::json&,SettingSource> resolve(const std::array<std::optional<nlohmann::json>,6>& values) {
    for(std::size_t i=6;i>0;--i)if(values[i-1])return {*values[i-1],static_cast<SettingSource>(i-1)};
    throw std::logic_error("Setting default missing");
}
}
const char* settingSourceName(SettingSource source) {
    static const char* names[]={"default","default-file","user-file","project","command-line","console"};
    return names[index(source)];
}
void SettingRegistry::checkThread() const { if(owner_!=std::this_thread::get_id())throw std::logic_error("Settings require owner thread"); }
void SettingRegistry::validate(const Entry& entry, const Json& value, SettingSource source, bool stageProjectPresets) const {
    index(source);
    const auto& d=entry.descriptor;const auto& base=d.defaultValue;
    const bool staging = stageProjectPresets && source == SettingSource::Project && projectStartup(d);
    if (source != SettingSource::Default && (d.readOnly || (d.startupOnly && started_ && !staging)))
        throw std::invalid_argument("Setting is immutable in this lifecycle: " + d.name);
    const bool match=base.is_boolean()?value.is_boolean():base.is_string()?value.is_string():base.is_number_integer()?value.is_number_integer():base.is_number_float()?value.is_number():false;
    if(!match)throw std::invalid_argument("Setting type mismatch: "+d.name);
    if(value.is_number()) { const auto v=value.get<double>();if(!std::isfinite(v)||(d.minimum&&v<*d.minimum)||(d.maximum&&v>*d.maximum))throw std::invalid_argument("Setting outside range: "+d.name); }
    if(value.is_string()&&value.get_ref<const std::string&>().size()>65536)throw std::invalid_argument("Setting text exceeds budget");
}
void SettingRegistry::add(SettingDescriptor d) {
    checkThread();if(started_||d.name.empty()||d.name.size()>256||entries_.count(d.name)||entries_.size()>=1024)throw std::invalid_argument("Invalid setting registration");
    if((d.minimum&&!std::isfinite(*d.minimum))||(d.maximum&&!std::isfinite(*d.maximum))||(d.minimum&&d.maximum&&*d.minimum>*d.maximum))throw std::invalid_argument("Invalid setting bounds");
    Entry entry;entry.descriptor=std::move(d);validate(entry,entry.descriptor.defaultValue,SettingSource::Default);
    entry.layers[0]=entry.descriptor.defaultValue;entry.pending=entry.layers;entries_.emplace(entry.descriptor.name,std::move(entry));
    descriptions_.reset();
}
void SettingRegistry::addPreset(std::string selector, std::string description, const std::vector<Json>& rows) {
    checkThread();
    if (started_ || rows.empty() || rows.size() > 32 || !rows.front().is_object() || rows.front().empty())
        throw std::invalid_argument("Invalid setting preset: " + selector);

    // Validate and allocate the entire table before publishing its selector.
    // An explicit field is always stronger than a preset, even across layers.
    std::map<std::string, std::shared_ptr<Preset>> bindings;
    for (const auto& item : rows.front().items()) {
        auto field = entries_.find(item.key());
        if (field == entries_.end() || field->second.selector || field->second.preset)
            throw std::invalid_argument("Unknown or overlapping preset field: " + item.key());
        auto column = std::make_shared<Preset>();
        column->selector = selector;
        column->values.reserve(rows.size());
        bindings.emplace(item.key(), std::move(column));
    }
    for (const auto& row : rows) {
        if (!row.is_object() || row.size() != bindings.size())
            throw std::invalid_argument("Inconsistent setting preset: " + selector);
        for (auto& [name, column] : bindings) {
            if (!row.contains(name)) throw std::invalid_argument("Missing preset field: " + name);
            validate(entries_.at(name), row.at(name), SettingSource::Project);
            column->values.push_back(row.at(name));
        }
    }
    add({selector, std::move(description), -1, -1., static_cast<double>(rows.size() - 1), false, true, true});
    entries_.at(selector).selector = true;
    for (auto& [name, column] : bindings) entries_.at(name).preset = std::move(column);
}

SettingRegistry::Resolved SettingRegistry::resolveEntry(const Entry& entry, bool pending) const {
    const auto [value, source] = resolve(pending ? entry.pending : entry.layers);
    if (source == SettingSource::Default && entry.preset) {
        const auto& selector = entries_.at(entry.preset->selector);
        const auto [selection, origin] = resolve(pending ? selector.pending : selector.layers);
        const auto row = selection.get<int>();
        if (row >= 0) return {entry.preset->values.at(static_cast<std::size_t>(row)), origin, true};
    }
    return {value, source, false};
}

SettingResult SettingRegistry::set(const std::string& name,Json value,SettingSource source) {
    checkThread();
    try {
        if (source == SettingSource::Default) throw std::invalid_argument("Default belongs to declaration");
        auto& entry = entries_.at(name);
        validate(entry, value, source);
        entry.pending[index(source)] = std::move(value);
        descriptions_.reset();
        return {true, {}};
    } catch (const std::exception& error) {
        return {false, error.what()};
    }
}
SettingResult SettingRegistry::reset(const std::string& name, SettingSource source) {
    checkThread();
    try {
        if (source == SettingSource::Default) throw std::invalid_argument("Default belongs to declaration");
        auto& entry = entries_.at(name);
        validate(entry, entry.descriptor.defaultValue, source);
        entry.pending[index(source)].reset();
        descriptions_.reset();
        return {true, {}};
    } catch (const std::exception& error) {
        return {false, error.what()};
    }
}
SettingResult SettingRegistry::stageProjectRestart(const std::string& name, std::optional<Json> value) {
    checkThread();
    try {
        auto& entry = entries_.at(name);
        if (!started_ || !entry.projectRestart())
            throw std::invalid_argument("Expected a project startup preset: " + name);
        if (value) validate(entry, *value, SettingSource::Project, true);
        entry.pending[index(SettingSource::Project)] = std::move(value);
        descriptions_.reset();
        return {true, {}};
    } catch (const std::exception& error) {
        return {false, error.what()};
    }
}

SettingResult SettingRegistry::replaceLayer(const Json& values, SettingSource source, bool stageProjectPresets) {
    checkThread();try {
        if(source==SettingSource::Default||!values.is_object()||values.dump().size()>2*1024*1024)throw std::invalid_argument("Invalid setting layer");
        auto candidate=entries_;
        for(const auto& field:values.items())validate(candidate.at(field.key()),field.value(),source,stageProjectPresets);
        for(auto& [name,e]:candidate) {
            if(e.pending[index(source)]&&!values.contains(name))validate(e,e.descriptor.defaultValue,source,stageProjectPresets);
            e.pending[index(source)].reset();
        }
        for(const auto& field:values.items())candidate.at(field.key()).pending[index(source)]=field.value();
        entries_.swap(candidate);
        descriptions_.reset();
        return {true,{}};
    }catch(const std::exception& error){return {false,error.what()};}
}
void SettingRegistry::applyPending() {
    checkThread();
    bool changed = false;
    for (auto& [name, entry] : entries_) {
        if (started_ && projectStartup(entry.descriptor)) continue;
        if (entry.layers != entry.pending) {
            entry.layers = entry.pending;
            changed = true;
        }
    }
    if (changed) {
        ++revision_;
        descriptions_.reset();
    }
}
void SettingRegistry::start() {
    checkThread();
    applyPending();
    if (!started_) {
        started_ = true;
        descriptions_.reset();
    }
}
SettingRegistry::Json SettingRegistry::get(const std::string& name) const {checkThread();return resolveEntry(entries_.at(name), false).value;}
SettingSource SettingRegistry::source(const std::string& name) const {checkThread();return resolveEntry(entries_.at(name), false).source;}
std::shared_ptr<const SettingRegistry::Json> SettingRegistry::descriptionSnapshot() const {
    checkThread();
    if (!descriptions_) descriptions_ = std::make_shared<const Json>(describe());
    return descriptions_;
}
SettingRegistry::Json SettingRegistry::describe(const std::string& search) const {
    checkThread();Json result=Json::object();for(const auto& [name,e]:entries_) {
        if(name.find(search)==std::string::npos&&e.descriptor.description.find(search)==std::string::npos)continue;
        const auto [value, source, inherited] = resolveEntry(e, false);
        const auto [pending, pendingSource, pendingInherited] = resolveEntry(e, true);
        const auto& d=e.descriptor;
        Json layers=Json::object();for(std::size_t i=0;i<6;++i)if(e.layers[i])layers[settingSourceName(static_cast<SettingSource>(i))]=*e.layers[i];
        result[name]={{"type",d.defaultValue.is_boolean()?"boolean":d.defaultValue.is_string()?"string":d.defaultValue.is_number_integer()?"integer":"number"},{"description",d.description},{"value",value},{"default",d.defaultValue},{"source",settingSourceName(source)},
            {"pending",pending},{"pendingSource",settingSourceName(pendingSource)},{"layers",layers},{"readOnly",d.readOnly},{"persistent",d.persistent},{"startupOnly",d.startupOnly},{"editorVisible",d.editorVisible}};
        if (e.projectRestart()) {
            const auto& pendingProject = e.pending[index(SettingSource::Project)];
            result[name]["projectRestart"] = started_;
            result[name]["restartChanged"] = pendingProject != e.layers[index(SettingSource::Project)];
            result[name]["restartProjectValue"] = pendingProject ? *pendingProject : Json(nullptr);
        }
        if (e.preset) {
            result[name]["preset"] = e.preset->selector;
            result[name]["presetValues"] = e.preset->values;
            result[name]["inherited"] = inherited;
            result[name]["pendingInherited"] = pendingInherited;
        }
        if(d.minimum)result[name]["minimum"]=*d.minimum;if(d.maximum)result[name]["maximum"]=*d.maximum;
    }return result;
}
void SettingRegistry::saveUser(const std::filesystem::path& path) const {
    saveLayer(path,SettingSource::UserFile);
}
void SettingRegistry::saveLayer(const std::filesystem::path& path,SettingSource source) const {
    checkThread();const auto layer=index(source);if(source!=SettingSource::Project&&source!=SettingSource::UserFile)throw std::invalid_argument("Only persistent settings layers can be saved");
    Json values = Json::object();
    for (const auto& [name, e] : entries_) {
        const bool staged = started_ && source == SettingSource::Project && projectStartup(e.descriptor);
        const auto& value = staged ? e.pending[layer] : e.layers[layer];
        if (e.descriptor.persistent && !e.descriptor.readOnly && value) values[name] = *value;
    }
    if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
    auto pending=path;pending+=".pending";
    {std::ofstream output(pending,std::ios::binary);output<<Json{{"schemaVersion",1},{"values",values}}.dump(2);if(!output)throw std::runtime_error("Settings save failed");}
    std::filesystem::copy_file(pending,path,std::filesystem::copy_options::overwrite_existing);std::filesystem::remove(pending);
}
SettingResult SettingRegistry::load(const std::filesystem::path& path,SettingSource source) {
    checkThread();try {
        if(!std::filesystem::exists(path))return {true,{}};
        if(std::filesystem::file_size(path)>2*1024*1024)throw std::invalid_argument("Settings file exceeds budget");
        std::ifstream input(path);const auto data=Json::parse(input);
        if(!data.is_object()||data.size()!=2||!data.at("schemaVersion").is_number_integer()||data.at("schemaVersion")!=1)throw std::invalid_argument("Unsupported settings schema");
        return replaceLayer(data.at("values"),source);
    }catch(const std::exception& error){return {false,error.what()};}
}
}
