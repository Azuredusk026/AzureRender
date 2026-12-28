#include "editor/workbench/WorkbenchPresetService.hpp"

#include "editor/EditorContext.hpp"
#include "editor/commands/EditRegistry.hpp"
#include "editor/workbench/WorkbenchPresetFiles.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/RenderEnvironmentConfiguration.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;
constexpr char filename[] = "workbench-presets.json";

void validateName(const std::string& name, bool editing = false) {
    if (name.size() > WorkbenchPresetService::maxNameBytes ||
        std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; }) ||
        name.find("##") != std::string::npos ||
        (!editing && (name.empty() || name.front() == ' ' || name.back() == ' ')))
        throw EditRejection("Use a draft name of 1 to 80 bytes without outer spaces or double hashes");
    // Validate UTF-8 before using a name as a UI label or a JSON string.
    try {
        static_cast<void>(Json(name).dump());
    } catch (const Json::exception&) {
        throw EditRejection("Draft names require valid UTF-8");
    }
}

Json snapshot(const RenderSettings& settings) {
    auto values = encodeRenderEnvironment(settings);
    values.update(encodePostControls(settings, false));
    values.update({{"renderPath", static_cast<unsigned>(settings.renderPath)},
                   {"localLightStrength", settings.localLightStrength},
                   {"layeredView", settings.layered.view}, {"layeredLight", settings.layered.light},
                   {"layeredWeather", settings.layered.weather}, {"layeredBlur", settings.layered.blur},
                   {"antiAliasing", settings.antiAliasing},
                   {"outline", settings.outline.strength},
                   {"shadowRadius", settings.shadow.maximumFilterRadiusTexels}});
    if (settings.pipeline) values.update(encodeRenderPipeline(*settings.pipeline));
    return values;
}

Json parseLibrary(const std::string& bytes) {
    if (bytes.find('\0') != std::string::npos)
        throw EditRejection("Unexpected null byte in draft library");
    using Event = Json::parse_event_t;
    std::vector<std::set<std::string>> keys;
    const auto guard = [&](int depth, Event event, Json& value) {
        if (depth > 8) throw EditRejection("Draft library is nested too deeply");
        if (event == Event::object_start) keys.emplace_back();
        if (event == Event::key && !keys.back().insert(value.get<std::string>()).second)
            throw EditRejection("Duplicate key in draft library");
        if (event == Event::object_end) keys.pop_back();
        return true;
    };
    try {
        const auto data = Json::parse(bytes, guard);
        if (!data.is_object() || data.size() != 2 || !data.contains("schemaVersion") ||
            !data.at("schemaVersion").is_number_integer() ||
            data.at("schemaVersion") != WorkbenchPresetService::schemaVersion ||
            !data.contains("drafts") || !data.at("drafts").is_array() ||
            data.at("drafts").size() > WorkbenchPresetService::maxDrafts)
            throw EditRejection("Expected a version 1 library with at most 64 drafts");
        return data.at("drafts");
    } catch (const Json::exception&) {
        throw EditRejection("Invalid JSON in workbench-presets.json");
    }
}
}  // namespace

// Decode once on the command path. A sparse overlay leaves unrelated fields and
// live viewport overrides alone, including fields introduced by newer renderers.
struct WorkbenchPresetService::Overlay {
    Json values;
    std::optional<RenderPipelineSelection> pipeline;
    std::optional<RenderSettings::RenderPath> path;
    std::optional<std::uint32_t> sampling;
    std::optional<float> localLight, outline, shadowRadius, exposure, intensity, rotation;
    std::optional<unsigned> layeredView;
    std::optional<float> layeredLight, layeredWeather, layeredBlur;
    std::vector<std::function<void(RenderSettings&)>> post;
    std::optional<SkyMode> sky;
    std::optional<std::array<float, 3>> color;
};

struct WorkbenchPresetService::Library {
    std::map<std::string, Json> drafts;
    WorkbenchPresetFiles::Bytes bytes;
    // A reload of externally changed bytes detaches the old file history.
    std::uint64_t generation = 0;
};

const nlohmann::json& WorkbenchPresetService::valueSchema() {
    static const Json schema = [] {
        const auto number = [](double minimum, double maximum, const char* type = "number") {
            return Json{{"type", type}, {"minimum", minimum}, {"maximum", maximum}};
        };
        const auto environment = [&](const std::string& name, const char* type = "number") {
            const auto& field = renderEnvironmentProperty(name);
            return number(field.minimum, field.maximum, type);
        };
        const Json id = {{"type", "string"}, {"maxLength", 128}};
        Json properties = {
            {"pipelineId", id},
            {"featureIds", {{"type", "array"}, {"items", id}, {"maxItems", 128}}},
            {"renderPath", number(static_cast<unsigned>(RenderSettings::RenderPath::Traditional),
                                  static_cast<unsigned>(RenderSettings::RenderPath::DynamicRendering), "integer")},
            {"localLightStrength", number(0, 2)},
            {"layeredView", number(0, 6, "integer")}, {"layeredLight", number(0, 2)},
            {"layeredWeather", number(0, 2)}, {"layeredBlur", number(0, 2)},
            {"antiAliasing", number(0, 4, "integer")},
            {"outline", number(0, 2)},
            {"shadowRadius", number(1, 16)},
            {"exposure", environment("exposure")},
            {"skyMode", environment("skyMode", "integer")},
            {"skyColor", {{"type", "array"}, {"items", environment("skyColor")},
                          {"minItems", 3}, {"maxItems", 3}}},
            {"skyIntensity", environment("skyIntensity")},
            {"skyRotation", environment("skyRotation")}
        };
        visitPostControls([&](const char* key, auto field, double lo, double hi) {
            using T = std::decay_t<decltype(postControl(std::declval<RenderSettings&>(), field))>;
            if constexpr (std::is_same_v<T, bool>) properties[key] = {{"type", "boolean"}};
            else if constexpr (std::is_same_v<T, ToneCurve>)
                properties[key] = {{"type", "string"}, {"enum", {"aces", "neutral"}}};
            else if constexpr (std::is_same_v<T, float> || std::is_same_v<T, std::optional<float>>)
                properties[key] = number(lo, hi);
            else properties[key] = {{"type", "array"}, {"items", number(lo, hi)},
                                    {"minItems", T{}.size()}, {"maxItems", T{}.size()}};
        });
        return Json{{"type", "object"}, {"properties", properties}};
    }();
    return schema;
}

void WorkbenchPresetService::setCatalog(const std::vector<RenderPipelineSelection>& pipelines,
                                        const std::vector<std::string>& features, bool dynamicSupported,
                                        std::function<void(const RenderPipelineSelection&)> validator) {
    std::set<std::string> pipelineIds;
    const std::set<std::string> featureIds(features.begin(), features.end());
    if (featureIds.count("") || featureIds.size() != features.size())
        throw std::invalid_argument("Invalid render feature catalog");
    for (const auto& pipeline : pipelines) {
        pipeline.validate();
        if (!pipelineIds.insert(pipeline.pipelineId).second)
            throw std::invalid_argument("Duplicate pipeline in workbench catalog");
        for (const auto& id : pipeline.featureIds)
            if (!featureIds.count(id)) throw std::invalid_argument("Unregistered pipeline feature: " + id);
    }
    pipelines_ = pipelines;
    features_ = features;
    dynamicSupported_ = dynamicSupported;
    validator_ = std::move(validator);
}

std::shared_ptr<const WorkbenchPresetService::Overlay>
WorkbenchPresetService::compile(const Json& values, bool checkDevice) const {
    EditRegistry::validate(values, valueSchema());
    if (values.empty()) throw EditRejection("Choose at least one preview field");
    if (values.contains("pipelineId") != values.contains("featureIds"))
        throw EditRejection("Specify a pipeline ID and its feature IDs together");

    RenderSettings settings;
    auto data = values;
    data["schemaVersion"] = RenderSettings::kSchemaVersion;
    try {
        decodeLevelRenderSettings(settings, data);
    } catch (const std::exception& e) {
        throw EditRejection(e.what());
    }
    auto result = std::make_shared<Overlay>();
    result->values = values;
    visitPostControls([&](const char* key, auto field, double, double) {
        if (values.contains(key))
            result->post.emplace_back([field, value = postControl(settings, field)](RenderSettings& target) {
                postControl(target, field) = value;
            });
    });
    if (settings.pipeline) {
        const auto& selection = *settings.pipeline;
        if (checkDevice && std::none_of(pipelines_.begin(), pipelines_.end(),
                [&](const auto& p) { return p.pipelineId == selection.pipelineId; }))
            throw EditRejection("Unavailable render pipeline: " + selection.pipelineId);
        if (checkDevice)
            for (const auto& id : selection.featureIds)
                if (std::find(features_.begin(), features_.end(), id) == features_.end())
                    throw EditRejection("Unavailable render feature: " + id);
        if (checkDevice && validator_) {
            try { validator_(selection); }
            catch (const std::exception& e) { throw EditRejection(e.what()); }
        }
        result->pipeline = selection;
    }
    if (values.contains("renderPath")) {
        result->path = static_cast<RenderSettings::RenderPath>(values.at("renderPath").get<unsigned>());
        if (checkDevice && *result->path == RenderSettings::RenderPath::DynamicRendering && !dynamicSupported_)
            throw EditRejection("Local Read (DRLR) is unavailable on this device");
    }
    if (values.contains("localLightStrength")) result->localLight = values.at("localLightStrength").get<float>();
    if (values.contains("layeredView")) result->layeredView = settings.layered.view;
    if (values.contains("layeredLight")) result->layeredLight = settings.layered.light;
    if (values.contains("layeredWeather")) result->layeredWeather = settings.layered.weather;
    if (values.contains("layeredBlur")) result->layeredBlur = settings.layered.blur;
    if (values.contains("antiAliasing")) result->sampling = settings.antiAliasing;
    if (values.contains("outline")) result->outline = settings.outline.strength;
    if (values.contains("shadowRadius")) result->shadowRadius = settings.shadow.maximumFilterRadiusTexels;
    if (values.contains("exposure")) result->exposure = settings.grade.exposureEv;
    if (values.contains("skyMode")) result->sky = settings.sky.mode;
    if (values.contains("skyColor")) result->color = settings.sky.color;
    if (values.contains("skyIntensity")) result->intensity = settings.sky.intensity;
    if (values.contains("skyRotation")) result->rotation = settings.sky.rotationDegrees;
    return result;
}

const std::optional<RenderPipelineSelection>&
WorkbenchPresetService::pipeline(const RenderSettings& level) const noexcept {
    return overlay_ && overlay_->pipeline ? overlay_->pipeline : level.pipeline;
}

std::optional<std::uint32_t> WorkbenchPresetService::sampling() const noexcept {
    return overlay_ ? overlay_->sampling : std::nullopt;
}

std::optional<RenderSettings::RenderPath> WorkbenchPresetService::renderPath() const noexcept {
    return overlay_ ? overlay_->path : std::nullopt;
}

std::optional<float> WorkbenchPresetService::localLightStrength() const noexcept {
    return overlay_ ? overlay_->localLight : std::nullopt;
}

std::optional<unsigned> WorkbenchPresetService::layeredView() const noexcept {
    return overlay_ ? overlay_->layeredView : std::nullopt;
}

void WorkbenchPresetService::applyAllocation(RenderSettings& settings) const {
    if (!overlay_) return;
    if (overlay_->pipeline) settings.pipeline = overlay_->pipeline;
    if (overlay_->sampling) settings.antiAliasing = *overlay_->sampling;
}

void WorkbenchPresetService::apply(RenderSettings& settings) const {
    if (!overlay_) return;
    applyAllocation(settings);
    const auto& o = *overlay_;
    if (o.path) settings.renderPath = *o.path;
    if (o.localLight) settings.localLightStrength = *o.localLight;
    if (o.layeredView) settings.layered.view = *o.layeredView;
    if (o.layeredLight) settings.layered.light = *o.layeredLight;
    if (o.layeredWeather) settings.layered.weather = *o.layeredWeather;
    if (o.layeredBlur) settings.layered.blur = *o.layeredBlur;
    if (o.outline) settings.outline.strength = *o.outline;
    if (o.shadowRadius) settings.shadow.maximumFilterRadiusTexels = *o.shadowRadius;
    if (o.exposure) settings.grade.exposureEv = *o.exposure;
    for (const auto& applyField : o.post) applyField(settings);
    if (o.sky) settings.sky.mode = *o.sky;
    if (o.color) settings.sky.color = *o.color;
    if (o.intensity) settings.sky.intensity = *o.intensity;
    if (o.rotation) settings.sky.rotationDegrees = *o.rotation;
}

void WorkbenchPresetService::previewFrame(RenderSettings& settings, float inheritedScatter) {
    if (observeNextFrame_ || active() || postView_ != "output") {
        observeNextFrame_ = false;
        beforeOverlay_ = FrameControls{settings.renderPath, settings.localLightStrength,
            settings.outline.strength, settings.shadow.maximumFilterRadiusTexels, settings.bloom, settings.grade,
            settings.lens, settings.sky, settings.layered,
            overlay_ && overlay_->sampling ? std::nullopt : std::optional(settings.antiAliasing)};
        if (!beforeOverlay_->bloom.scatter) beforeOverlay_->bloom.scatter = inheritedScatter;
        apply(settings);
        // Inspect a cut of the fused display transform without changing either
        // level data or draft parameters. Bloom isolation uses the host's HDR probe.
        if (postView_ == "scene") {
            const auto jitter = settings.grade.sourceJitterPixels;
            settings.bloom.enabled = false;
            settings.lens = {};
            settings.grade = {};
            settings.grade.toneMappingEnabled = false;
            settings.grade.sourceJitterPixels = jitter;
        } else if (postView_ == "tone") {
            auto& g = settings.grade;
            g.lutContribution = 0.F;
            g.lift = {};
            g.tint = g.gamma = {1.F, 1.F, 1.F};
            g.saturation = g.contrast = 1.F;
            g.vignetteStrength = 0.F;
        } else if (postView_ == "preLut") {
            settings.grade.lutContribution = 0.F;
        }
    } else if (beforeOverlay_) {
        beforeOverlay_.reset();
    }
}

RenderSettings WorkbenchPresetService::controls(const EditorContext& context) {
    observeNextFrame_ = true;
    auto settings = context.renderSettings();
    if (beforeOverlay_) {
        const auto& base = *beforeOverlay_;
        settings.renderPath = base.path;
        settings.localLightStrength = base.localLight;
        settings.bloom = base.bloom;
        settings.grade = base.grade;
        settings.lens = base.lens;
        settings.layered = base.layered;
        settings.outline.strength = base.outline;
        settings.shadow.maximumFilterRadiusTexels = base.shadowRadius;
        settings.sky = base.sky;
        if (base.sampling) settings.antiAliasing = *base.sampling;
    }
    apply(settings);
    return settings;
}

void WorkbenchPresetService::setName(const std::string& name) {
    validateName(name, true);
    name_ = name;
}

bool WorkbenchPresetService::hasStorage(const EditorContext& context) {
    return context.isProject() || !context.scenePath().empty();
}

void WorkbenchPresetService::preview(const Json& values) {
    if (values.empty() || values.contains("pipelineId") != values.contains("featureIds"))
        throw EditRejection("Supply preview fields and pair any pipeline with its features");
    auto merged = overlay_ ? overlay_->values : Json::object();
    merged.update(values);
    overlay_ = compile(merged, true);
}

void WorkbenchPresetService::releaseOverride(const std::string& field) {
    if (!overlay_ || !overlay_->values.contains(field))
        throw EditRejection("No active override for this field");
    auto remaining = overlay_->values;
    remaining.erase(field);
    if (field == "pipelineId" || field == "featureIds") {
        remaining.erase("pipelineId");
        remaining.erase("featureIds");
    }
    overlay_ = remaining.empty() ? nullptr : compile(remaining, true);
}

void WorkbenchPresetService::reload(const EditorContext& context) {
    auto next = std::make_shared<Library>();
    next->bytes = WorkbenchPresetFiles::read(context, filename);
    if (library_ && next->bytes == library_->bytes) return;
    if (library_) next->generation = library_->generation + 1;
    if (next->bytes) {
        for (const auto& row : parseLibrary(*next->bytes)) {
            if (!row.is_object() || row.size() != 2 || !row.contains("name") ||
                !row.at("name").is_string() || !row.contains("values"))
                throw EditRejection("Each draft must have a name and values");
            const auto name = row.at("name").get<std::string>();
            validateName(name);
            const auto& values = row.at("values");
            // A preset for another device can still be listed or deleted.
            static_cast<void>(compile(values, false));
            if (!next->drafts.emplace(name, values).second)
                throw EditRejection("Duplicate draft name: " + name);
        }
    }
    library_ = std::move(next);
    loadError_.clear();
}

void WorkbenchPresetService::ensureLoaded(const EditorContext& context) {
    if (library_) return;
    if (!loadError_.empty()) throw EditRejection(loadError_);
    try {
        reload(context);
    } catch (const std::exception& error) {
        loadError_ = error.what();
        throw;
    }
}

std::vector<std::string> WorkbenchPresetService::draftNames(const EditorContext& context) {
    if (!hasStorage(context)) return {};
    ensureLoaded(context);
    std::vector<std::string> names;
    names.reserve(library_->drafts.size());
    for (const auto& entry : library_->drafts) names.push_back(entry.first);
    return names;
}

nlohmann::json WorkbenchPresetService::draftValues(const EditorContext& context, const std::string& name) {
    if (!hasStorage(context)) throw EditRejection("Workbench draft storage is unavailable");
    validateName(name);
    ensureLoaded(context);
    const auto found = library_->drafts.find(name);
    if (found == library_->drafts.end()) throw EditRejection("Unknown draft: " + name);
    return found->second;
}

void WorkbenchPresetService::changeDraft(const EditorContext& context, const std::string& name,
                                          bool remove, bool replace) {
    validateName(name);
    ensureLoaded(context);
    auto next = std::make_shared<Library>(*library_);
    if (remove) {
        if (!next->drafts.erase(name)) throw EditRejection("Unknown draft: " + name);
    } else {
        if (!replace && next->drafts.count(name)) throw EditRejection("Draft already exists: " + name);
        auto values = snapshot(controls(context));
        static_cast<void>(compile(values, true));
        next->drafts[name] = std::move(values);
        if (next->drafts.size() > maxDrafts) throw EditRejection("The draft library is full");
    }
    auto rows = Json::array();
    for (const auto& entry : next->drafts)
        rows.push_back({{"name", entry.first}, {"values", entry.second}});
    next->bytes = Json{{"schemaVersion", schemaVersion}, {"drafts", rows}}.dump(2) + "\n";
    WorkbenchPresetFiles::replace(context, filename, library_->bytes, next->bytes);
    library_ = std::move(next);
    name_ = name;
}

void WorkbenchPresetService::applyDraft(const EditorContext& context, const std::string& name) {
    validateName(name);
    ensureLoaded(context);
    const auto found = library_->drafts.find(name);
    if (found == library_->drafts.end()) throw EditRejection("Unknown draft: " + name);
    if (WorkbenchPresetFiles::read(context, filename) != library_->bytes)
        throw EditRejection("Draft library has changed. Reload it before applying.");
    overlay_ = compile(found->second, true);
    name_ = name;
}

nlohmann::json WorkbenchPresetService::describe(const EditorContext& context, bool includeDrafts) {
    Json result = {{"schemaVersion", schemaVersion}, {"active", active()}, {"name", name_}, {"postView", postView_},
                   {"dynamicSupported", dynamicSupported_}, {"values", snapshot(controls(context))},
                   {"overrides", overlay_ ? overlay_->values : Json::object()}};
    if (includeDrafts) {
        result["drafts"] = draftNames(context);
        result["hasStorage"] = hasStorage(context);
        result["features"] = features_;
        auto options = Json::array();
        for (const auto& selection : pipelines_) options.push_back(encodeRenderPipeline(selection));
        result["pipelines"] = std::move(options);
    }
    return result;
}

std::function<void()> WorkbenchPresetService::checkpoint() {
    return [this, previous = overlay_, name = name_, view = postView_] {
        overlay_ = previous;
        name_ = name;
        postView_ = view;
    };
}

std::function<void()> WorkbenchPresetService::diskCheckpoint(const EditorContext& context) {
    ensureLoaded(context);
    return [this, &context, previous = library_, name = name_] {
        if (previous != library_) {
            if (previous->generation != library_->generation)
                throw EditRejection("This draft edit belongs to a previous library version");
            WorkbenchPresetFiles::replace(context, filename, library_->bytes, previous->bytes);
            library_ = previous;
        }
        name_ = name;
    };
}
}  // namespace azurerender
