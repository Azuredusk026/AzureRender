#include "render/features/layered2d/Layered2D.hpp"

#include "render/features/layered2d/LayeredParticles.hpp"
#include "assets/image/ImageCodec.hpp"
#include "assets/Layered2DProjection.hpp"
#include "assets/Layered2DBindings.hpp"
#include "render/RenderSettings.hpp"
#include "render/SampledTextureCache.hpp"
#include "render/features/FeatureColorPass.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace azurerender {
namespace {
using V4 = std::array<float, 4>;
constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr auto fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr auto sampler = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr unsigned gridVertices = 32 * 40 * 6;
struct LayerPush {
    V4 rect, tint, camera, canvas, material, motion, ambient, deform;
};
struct WeatherPush {
    V4 lens, amount, drift;
};
struct TransitionPush {
    WeatherPush before, after;
    V4 params;
};
struct Plate {
    RenderGraph::ResourceId image;
    WeatherPush weather;
};
struct LightBuffer {
    struct Light { V4 vectorRange, colorIntensity; };
    std::array<Light, 8> lights{};
};
static_assert(sizeof(LayerPush) == 128 && sizeof(WeatherPush) == 48 && sizeof(LightBuffer) == 256);
static_assert(sizeof(TransitionPush) == 112);
struct Draw {
    LayerPush push;
    VkDescriptorSet set;
    unsigned count;
};

float checked(float value, float min, float max) {
    if (!std::isfinite(value) || value < min || value > max)
        throw std::invalid_argument("2D presentation parameter out of bounds");
    return value;
}

V4 ambientLight(const Layered2DScene& scene, const Layered2DState& state, float light) {
    // Approximate warm and cool white adaptation around a neutral 6500 K.
    const float delta = checked(state.temperature.value_or(scene.temperature), 1500, 15000) - 6500.F;
    const auto ambient = state.ambient.value_or(scene.ambient);
    const float t = delta < 0 ? -delta / 5000.F : delta / 8500.F;
    const V4 white = delta < 0 ? V4{1.36F, .78F, .34F, 1} : V4{.62F, .88F, 1.38F, 1};
    V4 result{};
    for (unsigned i = 0; i < 3; ++i)
        result[i] = checked(ambient[i], 0, 8) * (1.F + (white[i] - 1.F) * t) * light;
    result[3] = light;
    return result;
}

unsigned bindingCount(const Layered2DScene& scene) {
    std::size_t count = scene.items.size();
    for (const auto& item : scene.items) count += item.variants.size();
    if (!count || count > 512 || scene.lights.size() > 8 || !(scene.size[0] > 0 && scene.size[1] > 0))
        throw std::invalid_argument("Invalid layered 2D scene");
    return static_cast<unsigned>(count);
}

// Only decoded while preparing a scene. Each path/semantic pair is read once.
class Sources {
public:
    Sources(rhi::IRhi& rhi, SampledTextureCache& cache, const std::filesystem::path& directory)
        : rhi_(rhi), cache_(cache), directory_(directory) {}
    SampledTextureBinding load(const std::string& file, TextureFilterSemantic semantic) {
        const auto key = std::make_pair(file, semantic);
        if (auto it = loaded_.find(key); it != loaded_.end()) return it->second;
        SampledTextureUpload upload;
        upload.semantic = semantic;
        upload.sampler.addressU = upload.sampler.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        const bool color = semantic == TextureFilterSemantic::Srgb;
        upload.format = color ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
        if (!rhi_.supportsSampledImage(upload.format, true))
            throw std::runtime_error("2D material requires linear RGBA sampling");
        upload.width = upload.height = 1;
        std::vector<std::uint8_t> pixels{255, 255, 255, 255};
        if (file.empty()) {
            if (semantic == TextureFilterSemantic::Normal) pixels = {128, 128, 255, 255};
        } else {
            auto image = decodeImageFile(directory_ / std::filesystem::u8path(file));
            upload.width = image.width;
            upload.height = image.height;
            texels_ += std::uint64_t(image.width) * image.height;
            if (image.width > 8192 || image.height > 8192 || texels_ > 64 * 1024 * 1024)
                throw std::invalid_argument("2D texture budget exceeded: " + file);
            pixels = convertImageToRgba8(std::move(image), color).pixels;
        }
        return loaded_.emplace(key, cache_.acquire(std::move(pixels), upload)).first->second;
    }
private:
    rhi::IRhi& rhi_;
    SampledTextureCache& cache_;
    std::filesystem::path directory_;
    std::uint64_t texels_{};
    std::map<std::pair<std::string, TextureFilterSemantic>, SampledTextureBinding> loaded_;
};
} // namespace

struct Layered2D::Impl {
    struct Slot {
        std::unique_ptr<FeatureBuffer> lights;
        rhi::GpuImage image{};
        VkImageView view{};
        VkFramebuffer frame{};
    };
    rhi::IRhi& backend;
    std::shared_ptr<const Layered2DScene> scene;
    VkExtent2D extent;
    unsigned stride;
    std::vector<Slot> frames;
    SampledTextureCache textures;
    FeatureSampler linear;
    FeatureBindings materials, weather, transition;
    FeatureColorPass composite, mix;
    std::map<std::string, SampledTextureBinding> rules;
    VkFormat format;
    VkRenderPass pass{};
    VkPipeline pipeline{};
    std::unique_ptr<LayeredParticles> particles;

    Impl(const RenderContext& context, std::shared_ptr<const Layered2DScene> data,
         const std::filesystem::path& directory)
        : backend(*context.rhi), scene(std::move(data)), extent(context.renderExtent), stride(bindingCount(*scene)),
          frames(2 * context.maxFramesInFlight), textures(backend.allocator(), backend, false), linear(backend, VK_FILTER_LINEAR),
          materials(backend, {{0, sampler, 1, fragment}, {1, sampler, 1, fragment}, {2, sampler, 1, stages},
                              {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, fragment}},
                    stride * 2 * context.maxFramesInFlight, {stages, sizeof(LayerPush)}),
          weather(backend, {{0, sampler, 1, fragment}}, context.maxFramesInFlight, {fragment, sizeof(WeatherPush)}),
          transition(backend, {{0, sampler, 1, fragment}, {1, sampler, 1, fragment}, {2, sampler, 1, fragment}},
                     context.maxFramesInFlight, {fragment, sizeof(TransitionPush)}),
          composite(context, "fullscreen_triangle.vert", "layered_weather.frag", weather.layout(), false),
          mix(context, "fullscreen_triangle.vert", "layered_transition.frag", transition.layout(), false),
          format(context.sceneColorFormat) {
        try {
            if (!backend.supportsSampledImage(context.sceneColorFormat, true))
                throw std::runtime_error("2D composite needs linear scene color sampling");
            rhi::RenderPassDesc desc;
            desc.attachments.push_back({context.sceneColorFormat, VK_IMAGE_LAYOUT_UNDEFINED, sampled, true, true});
            desc.externalReadDependency = true;
            pass = backend.createRenderPass(desc);
            rhi::ScopedShaderModule vs(backend, readBinaryFile(context.shaderDirectory + "/layered_2d.vert.spv"));
            rhi::ScopedShaderModule fs(backend, readBinaryFile(context.shaderDirectory + "/layered_2d.frag.spv"));
            rhi::GraphicsPipelineDesc p;
            p.layout = materials.layout();
            p.renderPass = pass;
            p.colorAttachmentCount = 1;
            p.cullMode = VK_CULL_MODE_NONE;
            p.depthTest = p.depthWrite = false;
            p.vertexShader = vs.get();
            p.fragmentShader = fs.get();
            p.alphaBlend = p.premultipliedAlpha = true;
            pipeline = backend.createGraphicsPipeline(p);

            if (!scene->particles.empty())
                particles = std::make_unique<LayeredParticles>(context, pass, 2 * context.maxFramesInFlight, *scene);
            Sources sources(backend, textures, directory);
            rules.emplace("", sources.load("", TextureFilterSemantic::Linear));
            for (const auto& file : scene->rules)
                rules.emplace(file, sources.load(file, TextureFilterSemantic::Linear));
            for (unsigned index = 0; index < frames.size(); ++index) {
                auto& slot = frames[index];
                if (index < context.maxFramesInFlight) {
                    prepare(slot);
                    weather.image(index, 0, slot.view, linear.get(), sampled);
                    transition.image(index, 1, slot.view, linear.get(), sampled);
                }
                slot.lights = std::make_unique<FeatureBuffer>(backend.allocator(), sizeof(LightBuffer), true);
                unsigned set = index * stride;
                for (const auto& item : scene->items) {
                    const auto normal = sources.load(item.normal, TextureFilterSemantic::Normal);
                    const auto mask = sources.load(item.mask, TextureFilterSemantic::Linear);
                    const auto bind = [&](const std::string& path) {
                        auto image = sources.load(path, TextureFilterSemantic::Srgb);
                        materials.image(set, 0, image.view, image.sampler, sampled);
                        materials.image(set, 1, normal.view, normal.sampler, sampled);
                        materials.image(set, 2, mask.view, mask.sampler, sampled);
                        materials.buffer(set, 3, slot.lights->value());
                        ++set;
                    };
                    bind(item.image);
                    for (const auto& path : item.variants) bind(path);
                }
            }
            textures.seal();
        } catch (...) { release(); throw; }
    }
    ~Impl() { release(); }
    // Only allocate an extra FP16 target when this flight slot actually blends.
    // Swapchain generation and scene retirement also retire these attachments.
    void prepare(Slot& slot) {
        if (!slot.image.image)
            slot.image = backend.allocator().createImage2D(extent.width, extent.height, format,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        if (!slot.view)
            slot.view = backend.createImageView(slot.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        if (!slot.frame)
            slot.frame = backend.createFramebuffer({pass, {slot.view}, extent.width, extent.height});
    }
    void release() noexcept {
        particles.reset();
        for (auto& slot : frames) {
            if (slot.frame) backend.destroyFramebuffer(slot.frame);
            if (slot.view) backend.destroyImageView(slot.view);
            if (slot.image.image) backend.allocator().destroyImage(slot.image);
        }
        if (pipeline) backend.destroyPipeline(pipeline);
        if (pass) backend.destroyRenderPass(pass);
    }

    void uploadLights(const Slot& slot, const Layered2DState& state) {
        if ((!state.lightVectors.empty() && state.lightVectors.rbegin()->first >= scene->lights.size()) ||
            (!state.lightColors.empty() && state.lightColors.rbegin()->first >= scene->lights.size()))
            throw std::invalid_argument("Unknown 2D light index");
        LightBuffer data;
        for (unsigned i = 0; i < scene->lights.size(); ++i) {
            const auto& light = scene->lights[i];
            const auto it = state.lightVectors.find(i);
            const auto& v = it == state.lightVectors.end() ? light.vector : it->second;
            for (float f : v) checked(f, -100000, 100000);
            if (!light.range && std::hypot(v[0], v[1], v[2]) < 1e-5F)
                throw std::invalid_argument("Direction for 2D light cannot be zero");
            V4 color{light.color[0], light.color[1], light.color[2], light.intensity};
            if (const auto tint = state.lightColors.find(i); tint != state.lightColors.end()) {
                color = tint->second;
                for (unsigned j = 0; j < 4; ++j) checked(color[j], 0, j == 3 ? 32.F : 8.F);
            }
            data.lights[i] = {{v[0], v[1], v[2], light.range}, color};
        }
        const auto& buffer = slot.lights->value();
        if (!buffer.mapped) throw std::runtime_error("2D light data is not mapped");
        std::memcpy(buffer.mapped, &data, sizeof(data));
        backend.allocator().flush(buffer, 0, sizeof(data));
    }

    Plate renderPlate(RenderGraph& graph, unsigned index, const RenderSettings::Layered& controls,
                      const Layered2DState& state, float seconds, bool outgoing) {
        if (state.seconds) seconds = checked(*state.seconds, 0, 86400);
        if (!std::isfinite(seconds)) throw std::invalid_argument("Invalid layered 2D time");
        const auto& slot = frames.at(index);
        uploadLights(slot, state);
        const float width = scene->size[0], height = scene->size[1];
        const float density = Layered2DProjection::density(*scene, checked(state.zoom, .01F, 100),
            static_cast<float>(extent.width), static_cast<float>(extent.height));
        const float cameraX = scene->camera[0] + checked(state.camera[0], -100000, 100000);
        const float cameraY = scene->camera[1] + checked(state.camera[1], -100000, 100000);
        const auto ambient = ambientLight(*scene, state, checked(state.lightScale, 0, 8) * controls.light);
        const float focus = checked(state.focus.value_or(scene->focus), 0, 1);
        const float aperture = checked(state.aperture.value_or(scene->aperture), 0, 32);
        const auto& projection = state.projection;
        checked(projection[0], -100000, 100000);
        checked(projection[1], -100000, 100000);
        checked(projection[2], 0, 1);
        std::vector<Draw> draws;
        draws.reserve(scene->items.size());
        unsigned set = index * stride, matched = 0, motions = 0, deformations = 0;
        for (const auto& item : scene->items) {
            Layered2DPose pose;
            if (const auto it = state.poses.find(item.id); it != state.poses.end()) { pose = it->second; ++matched; }
            float sway = item.sway, breath = item.breath;
            if (const auto it = state.motion.find(item.id); it != state.motion.end()) {
                sway = checked(it->second[0], 0, 128);
                breath = checked(it->second[1], 0, 128);
                ++motions;
            }
            auto deform = item.deform;
            if (const auto it = state.deform.find(item.id); it != state.deform.end()) {
                deform = it->second;
                ++deformations;
            }
            checked(deform[0], 0, 128);
            checked(deform[1], 0, 128);
            checked(deform[2], 0, 16);
            checked(deform[3], -1000, 1000);
            if (pose.variant > item.variants.size()) throw std::invalid_argument("Unknown 2D variant: " + item.id);
            const auto descriptor = materials.set(set + pose.variant);
            set += 1 + static_cast<unsigned>(item.variants.size());
            auto tint = item.tint;
            tint[3] *= checked(pose.opacity, 0, 1);
            auto rect = item.rect;
            for (unsigned i = 0; i < 2; ++i) {
                rect[i] += checked(pose.offset[i], -100000, 100000) + .5F * rect[i + 2] * (1.F - pose.scale);
                rect[i + 2] *= checked(pose.scale, .01F, 100);
            }
            if (!tint[3]) continue;
            const float blur = std::abs(item.depth - focus) * aperture * controls.blur;
            const bool mesh = state.meshEnabled && (sway > 0 || breath > 0 || deform[0] > 0 || deform[1] > 0);
            const float flags = float(unsigned(mesh) | (unsigned(item.flipY) << 1));
            const auto delta = Layered2DProjection::shift(*scene, state, item);
            draws.push_back({{rect, tint,
                {delta[0], delta[1],
                 density / extent.width, density / extent.height},
                {width, height, item.depth, seconds},
                {item.rim, item.emission, blur, static_cast<float>(scene->lights.size())},
                {sway, breath, flags, static_cast<float>(controls.view)}, ambient, deform},
                descriptor, mesh ? gridVertices : 6u});
        }
        if (matched != state.poses.size()) throw std::invalid_argument("Unknown layered 2D pose target");
        if (motions != state.motion.size()) throw std::invalid_argument("Unknown layered 2D motion target");
        if (deformations != state.deform.size()) throw std::invalid_argument("Unknown 2D deformation target");
        if (!particles && !state.particleOpacity.empty()) throw std::invalid_argument("No particle emitters in scene");
        LayeredParticles::Frame effects;
        if (particles && state.particlesEnabled && controls.view < 2)
            effects = particles->simulate(graph, index, *scene, state, seconds, outgoing);
        rhi::ImageBarrierDesc initial{};
        initial.image = slot.image.image;
        const auto plate = graph.importImage(outgoing ? "layered-2d-outgoing" : "layered-2d-radiance", initial, slot.view);
        const auto lights = slot.lights->import(graph, outgoing ? "layered-2d-previous-lights" : "layered-2d-lights", true);
        const auto layerPass = graph.addGraphicsPass(outgoing ? "layered-2d-previous" : "layered-2d-lighting",
            {pass, slot.frame, extent, {VkClearValue{}}},
            [this, index, density, draws = std::move(draws), batches = std::move(effects.batches)]
            (rhi::ICommandRecorder& commands) {
                commands.setViewport(float(extent.width), float(extent.height));
                commands.setScissor(extent);
                auto batch = batches.begin();
                bool bound = false;
                const auto emit = [&] {
                    particles->record(commands, index, *batch++, 2 * density / extent.width, 2 * density / extent.height);
                    bound = false;
                };
                for (const auto& draw : draws) {
                    // Stable back-to-front merge. Emitters follow sprites at the same depth.
                    while (batch != batches.end() && batch->depth < draw.push.canvas[2]) emit();
                    if (!bound) commands.bindPipeline(pipeline);
                    bound = true;
                    commands.bindDescriptorSet(materials.layout(), draw.set);
                    commands.pushConstants(materials.layout(), stages, 0, &draw.push, sizeof(draw.push));
                    commands.draw(draw.count);
                }
                while (batch != batches.end()) emit();
            });
        if (effects.vertices) graph.use(layerPass, *effects.vertices, RenderGraphUsage::VertexStorage, false);
        graph.use(layerPass, lights, RenderGraphUsage::FragmentStorage, false);
        graph.attachment(layerPass, plate, RenderGraphUsage::ColorAttachment, sampled);
        const auto effect = [&](float value) { return controls.view ? 0.F : checked(value, 0, 1) * controls.weather; };
        const WeatherPush fx{
            {seconds, float(extent.width) / extent.height, scene->origin[0], scene->origin[1]},
            {effect(state.rain.value_or(scene->rain)), effect(state.ripple.value_or(scene->ripple)),
             effect(state.beams.value_or(scene->beams)), effect(state.bokeh.value_or(scene->bokeh))},
            {cameraX / width, cameraY / height, 0, 0}};
        return {plate, fx};
    }

    void schedule(RenderGraph& graph, const SceneGraphResources& resources, unsigned index,
                  const RenderSettings::Layered& controls, const Layered2DState& state, float seconds) {
        if (controls.view == 6) return;
        const auto flights = static_cast<unsigned>(frames.size() / 2);
        if (index >= flights) throw std::invalid_argument("Invalid 2D frame slot");
        const auto current = renderPlate(graph, index, controls, state, seconds, false);
        if (!state.transition || controls.view || state.transition->progress == 1.F) {
            const auto resolve = composite.schedule(graph, resources, extent, "layered-2d-composite",
                                                    weather.set(index), current.weather);
            graph.use(resolve, current.image, RenderGraphUsage::Sampled, false);
            return;
        }
        const auto& fx = *state.transition;
        const auto rule = rules.find(fx.rule);
        if (!fx.outgoing || fx.outgoing->transition || !fx.outgoing->seconds ||
            static_cast<unsigned>(fx.mode) >= Layered2DTransition::names.size() || rule == rules.end() ||
            (fx.mode == Layered2DTransition::Mode::Wipe && fx.rule.empty()))
            throw std::invalid_argument("Invalid 2D transition source or rule");
        auto& slot = frames.at(index + flights);
        prepare(slot);
        auto beforeControls = controls;
        const auto& post = fx.outgoing->post;
        if (post.layeredLight) beforeControls.light = *post.layeredLight;
        if (post.layeredWeather) beforeControls.weather = *post.layeredWeather;
        if (post.layeredBlur) beforeControls.blur = *post.layeredBlur;
        const auto previous = renderPlate(graph, index + flights, beforeControls, *fx.outgoing, seconds, true);
        transition.image(index, 0, slot.view, linear.get(), sampled);
        transition.image(index, 2, rule->second.view, rule->second.sampler, sampled);
        const TransitionPush push{previous.weather, current.weather,
            {static_cast<float>(fx.mode), checked(fx.progress, 0, 1), checked(fx.amount, 0, 1), checked(fx.softness, .001F, .5F)}};
        const auto resolve = mix.schedule(graph, resources, extent, "layered-2d-transition", transition.set(index), push);
        graph.use(resolve, previous.image, RenderGraphUsage::Sampled, false);
        graph.use(resolve, current.image, RenderGraphUsage::Sampled, false);
    }
};

Layered2D::Layered2D(const RenderContext& context, std::shared_ptr<const Layered2DScene> scene,
                     const std::filesystem::path& directory) {
    if (!scene || !context.rhi || !context.renderExtent.width || !context.renderExtent.height ||
        !context.maxFramesInFlight) throw std::invalid_argument("Incomplete 2D layer context");
    impl_ = std::make_unique<Impl>(context, std::move(scene), directory);
}
Layered2D::~Layered2D() = default;
bool Layered2D::matches(const std::shared_ptr<const Layered2DScene>& scene) const { return impl_->scene == scene; }
bool Layered2D::updateParameters(const std::shared_ptr<const Layered2DScene>& previous,
                                const std::shared_ptr<const Layered2DScene>& next) noexcept {
    if (!previous || !next || previous != impl_->scene || next == previous ||
        !sameLayeredBindings(*previous, *next)) return false;
    impl_->scene = next;
    return true;
}
void Layered2D::schedule(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                         const RenderSettings& settings, const Layered2DState& state, float seconds) {
    impl_->schedule(graph, resources, context.currentFrame, settings.layered, state, seconds);
}
} // namespace azurerender
