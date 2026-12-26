#include "render/features/lens/ScreenLens.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace azurerender;
using Signal = std::vector<float>;
constexpr float nearPlane = .1F, farPlane = 20.F;
constexpr auto hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr auto zFormat = VK_FORMAT_D32_SFLOAT;

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

double difference(const Signal& a, const Signal& b) {
    double sum = 0;
    for (std::size_t i = 0; i < a.size(); ++i) sum += std::abs(a[i] - b.at(i));
    return sum / a.size();
}

enum class View { Flat, Perspective, Orthographic };
struct Request {
    ScreenLensSettings settings;
    View view = View::Flat;
    float seconds = 1.5F;
};

struct Image {
    rhi::IRhi& backend;
    VkImageAspectFlags aspect;
    rhi::GpuImage image;
    VkImageView view;

    Image(rhi::IRhi& rhi, VkExtent2D size, bool depth)
        : backend(rhi), aspect(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT) {
        const auto format = depth ? zFormat : hdrFormat;
        const auto attachment = depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        image = backend.allocator().createImage2D(size.width, size.height, format, attachment |
                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        try { view = backend.createImageView(image.image, format, aspect, 1); }
        catch (...) { backend.allocator().destroyImage(image); throw; }
    }
    Image(const Image&) = delete;
    ~Image() {
        backend.destroyImageView(view);
        backend.allocator().destroyImage(image);
    }
    auto import(RenderGraph& graph, const char* name) const {
        rhi::ImageBarrierDesc initial{};
        initial.image = image.image;
        initial.aspectMask = aspect;
        return graph.importImage(name, initial, view);
    }
    void upload(VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkExtent2D size) const {
        VkBufferImageCopy copy{};
        copy.bufferOffset = offset;
        copy.imageSubresource = {aspect, 0, 0, 1};
        copy.imageExtent = {size.width, size.height, 1};
        vkCmdCopyBufferToImage(cmd, buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    }
};

struct Frame {
    Image color, depth;
    FeatureBuffer staging, output, depthCopy;

    Frame(rhi::IRhi& backend, VkExtent2D size, VkDeviceSize pixels)
        : color(backend, size, false), depth(backend, size, true),
          staging(backend.allocator(), pixels * 12, true, VK_BUFFER_USAGE_TRANSFER_SRC_BIT),
          output(backend.allocator(), pixels * 16, true),
          depthCopy(backend.allocator(), pixels * 4, true, VK_BUFFER_USAGE_TRANSFER_DST_BIT) {}

    // 三条色带分别位于前景、焦平面和远裁剪面。每个像素只有一个非零颜色通道。
    void prepare(VkExtent2D size, View view) {
        const auto& buffer = staging.value();
        auto* rgba = static_cast<std::uint16_t*>(buffer.mapped);
        auto* z = reinterpret_cast<float*>(rgba + size.width * size.height * 4);
        for (unsigned y = 0; y < size.height; ++y) {
            for (unsigned x = 0; x < size.width; ++x) {
                const auto i = y * size.width + x, band = 3 * x / size.width;
                rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 0;
                rgba[i * 4 + band] = (x + y) % 2 ? std::uint16_t{0x3c00} : std::uint16_t{0x4400}; // 1 或 4
                rgba[i * 4 + 3] = 0x3c00;
                const float distance = band == 0 ? 2.F : (band == 1 ? 5.F : farPlane);
                const float linear = (distance - nearPlane) / (farPlane - nearPlane);
                z[i] = view == View::Orthographic ? linear : linear * farPlane / distance;
            }
        }
        color.backend.allocator().flush(buffer, 0, buffer.size);
    }
};

VkImage inspect(const RenderGraph& graph, const Request& request, unsigned color, unsigned depth) {
    const auto& order = graph.executionOrder();
    const auto& s = request.settings;
    const bool wet = s.rain > 0 || s.ripple > 0;
    require(order.size() == (s.active() ? 4u : 2u), "Unexpected live lens pass count");
    if (!s.active()) return VK_NULL_HANDLE;
    const auto& first = graph.passes().at(order[1]);
    const auto& last = graph.passes().at(order[2]);
    const bool weather = wet && (s.weatherFirst || s.radius == 0);
    require(first.name == (weather ? "lens-weather" : "lens-defocus") &&
            last.name == (wet && s.radius > 0 ? (weather ? "lens-defocus" : "lens-weather") : "lens-resolve"),
            "Incorrect lens pass order or timing names");
    const auto temporary = first.writes.at(0);
    require(graph.image(temporary) != graph.image(color) && last.writes.at(0) == color &&
            first.reads.at(0) == color && last.reads.at(0) == temporary, "Lens feedback or wrong target");
    for (const auto* pass : {&first, &last}) {
        const bool spatial = request.view != View::Flat && pass->name == "lens-defocus";
        require(pass->graphicsPass && pass->writes.size() == 1 && pass->reads.size() == (spatial ? 2u : 1u) &&
                (!spatial || pass->reads[1] == depth), "Wrong lens depth dependency");
        for (const auto& use : pass->uses)
            require(use.usage == (use.write ? RenderGraphUsage::ColorAttachment : RenderGraphUsage::Sampled),
                    "Unexpected lens resource usage");
    }
    return graph.image(temporary);
}

void verify(test::VulkanComputeFixture& gpu, char** argv, VkExtent2D size) {
    auto& backend = *gpu.backend;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &gpu.allocator;
    context.renderExtent = size;
    context.sceneColorFormat = hdrFormat;
    context.depthFormat = zFormat;
    context.shaderDirectory = argv[1];
    context.maxFramesInFlight = 2;
    const auto pixels = size.width * size.height;
    Frame frames[2]{{backend, size, pixels}, {backend, size, pixels}};
    ScreenLens lens(context);
    FeatureSampler point(backend, VK_FILTER_NEAREST);
    FeatureBindings bindings(backend, {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
                                       {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}}, 2, {});
    FeatureComputeKernel probe(backend, argv[2], bindings.layout(), 1);
    for (unsigned i = 0; i < 2; ++i) {
        bindings.image(i, 0, frames[i].color.view, point.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        bindings.buffer(i, 1, frames[i].output.value());
    }

    const auto read = [&](Request left, Request right) {
        const Request requests[]{left, right};
        RenderGraph graphs[2];
        VkImage scratch[2]{};
        gpu.submit([&](auto& commands, VkCommandBuffer raw) {
            for (unsigned i = 0; i < 2; ++i) {
                auto& frame = frames[i];
                auto& graph = graphs[i];
                const auto& r = requests[i];
                const bool flat = r.view == View::Flat;
                frame.prepare(size, r.view);
                const auto color = frame.color.import(graph, "scene-color");
                const auto depth = flat ? UINT32_MAX : frame.depth.import(graph, "scene-depth");
                const auto seed = graph.addCommandPass("fixture-layers", [&, i, raw, flat](auto&) {
                    const auto buffer = frames[i].staging.value().buffer;
                    frames[i].color.upload(raw, buffer, 0, size);
                    if (!flat) frames[i].depth.upload(raw, buffer, pixels * 8, size);
                });
                graph.use(seed, color, RenderGraphUsage::TransferDst, true);
                if (!flat) graph.use(seed, depth, RenderGraphUsage::TransferDst, true);
                context.currentFrame = i;
                lens.schedule(graph, {color, depth, 0, 0}, context, r.settings, r.seconds, nearPlane, farPlane,
                              r.view == View::Orthographic, flat);
                const auto copy = graph.addCommandPass("probe", [&, i, flat](auto& cmd) {
                    probe.dispatchNoPush(cmd, 0, bindings.set(i), (size.width + 7) / 8, (size.height + 7) / 8);
                    const auto& out = frames[i].output.value();
                    cmd.bufferBarrier({out.buffer, 0, out.size, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                       VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
                    if (!flat) {
                        const auto& z = frames[i].depthCopy.value();
                        cmd.copyDepthImageToBuffer(frames[i].depth.image.image, z.buffer, size);
                        cmd.bufferBarrier({z.buffer, 0, z.size, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                           VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
                    }
                });
                graph.use(copy, color, RenderGraphUsage::ComputeSampled, false);
                if (!flat) graph.use(copy, depth, RenderGraphUsage::TransferSrc, false);
                graph.markSideEffect(copy);
                std::string error;
                if (!graph.compile(error)) throw std::runtime_error(error);
                scratch[i] = inspect(graph, r, color, depth);
            }
            // 先声明两帧再录制，捕获共用描述符或临时图导致的跨帧覆盖。
            require(!scratch[0] || scratch[0] != scratch[1], "Frame slots alias the same lens image");
            for (const auto& graph : graphs) graph.execute(&commands);
        });
        std::array<Signal, 2> signals;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& out = frames[i].output.value();
            gpu.allocator.invalidate(out, 0, out.size);
            const auto* data = static_cast<const float*>(out.mapped);
            signals[i].assign(data, data + pixels * 4);
            for (float v : signals[i]) require(std::isfinite(v), "Non-finite HDR");
            if (requests[i].view != View::Flat) {
                const auto& z = frames[i].depthCopy.value();
                gpu.allocator.invalidate(z, 0, z.size);
                const auto* input = static_cast<const char*>(frames[i].staging.value().mapped) + pixels * 8;
                require(!std::memcmp(z.mapped, input, pixels * 4), "Native depth changed");
            }
        }
        return signals;
    };

    const ScreenLensSettings blur{0, 0, 6, 5, 1};
    const auto rejected = [&](ScreenLensSettings settings, bool flat) {
        RenderGraph graph;
        const auto color = frames[0].color.import(graph, "scene-color");
        try {
            lens.schedule(graph, {color, UINT32_MAX, 0, 0}, context, settings, 0, nearPlane, farPlane, false, flat);
        } catch (const std::invalid_argument&) {
            return graph.passes().empty() && graph.resources().size() == 1;
        }
        return false;
    };
    require(rejected(blur, false) && rejected({0, 0, 12.1F}, true) &&
            rejected({std::numeric_limits<float>::quiet_NaN()}, true), "Invalid lens mutated the graph");
    const auto [base, flat] = read({}, {blur});
    require(base.front() == 4 && difference(base, flat) > .15, "Bypass or flat defocus failed");
    const auto [large, small] = read({{0, 0, 12}}, {{0, 0, 2}});
    const auto edge = size.height / 2 * size.width + (size.width + 2) / 3;
    require(large[4 * (edge - 8) + 1] > .01F && large[4 * (edge - 13) + 1] == 0 &&
            small[4 * (edge - 8) + 1] == 0 && small[4 * (edge - 1) + 1] > .01F, "Radius is not in pixels");
    const auto [perspective, ortho] = read({blur, View::Perspective}, {blur, View::Orthographic});
    require(difference(perspective, ortho) < .001, "Projection changed the focal plane");
    auto shifted = blur;
    shifted.focus = 2;
    auto wide = blur;
    wide.range = 40;
    const auto [refocused, allSharp] = read({shifted, View::Perspective}, {wide, View::Orthographic});
    require(base == allSharp, "Expanded focus range blurred the scene");
    double changes[3]{};
    for (unsigned i = 0; i < pixels; ++i) {
        const unsigned band = (i % size.width) * 3 / size.width;
        for (unsigned c = 0; c < 3; ++c) {
            const auto k = 4 * i + c;
            if (c != band) require(perspective[k] == 0 && refocused[k] == 0, "Silhouette leaked across depth");
            if (band == 1) require(perspective[k] == base[k], "Focus lost high frequency detail");
            if (band == 0) require(refocused[k] == base[k], "Refocusing did not lock near detail");
            changes[band] += std::abs((band == 1 ? refocused[k] : perspective[k]) - base[k]);
        }
    }
    for (double value : changes) require(value > pixels * .1, "Off-focus band remained sharp");

    const ScreenLensSettings rain{1}, ripple{0, 1};
    const auto [wet, locked] = read({rain}, {rain});
    const auto [later, waves] = read({rain, View::Flat, 2.F}, {ripple});
    bool refracted = false;
    for (std::size_t i = 0; i < wet.size(); ++i)
        if (wet[i] < base[i] - .05F) refracted = true;
    require(refracted && wet == locked && difference(wet, later) > .0001 && difference(base, waves) > .001,
            "Rain time, frame determinism or ripple refraction failed");
    auto both = blur;
    both.rain = both.ripple = 1;
    auto reversed = both;
    reversed.weatherFirst = true;
    const auto [after, before] = read({both, View::Perspective}, {reversed, View::Perspective});
    require(difference(after, before) > .001, "Weather order did not change radiance");
    const auto [again, tiny] = read({reversed, View::Perspective}, {{0, 0, .25F}});
    require(before == again && tiny == base, "Slot reuse or subpixel stability failed");
    std::cout << size.width << 'x' << size.height << " defocus=" << difference(base, perspective)
              << " weatherOrder=" << difference(after, before) << '\n';
}
} // namespace

int main(int argc, char** argv) try {
    require(argc == 3, "Expected shader directory and bloom pyramid readback probe");
    azurerender::test::VulkanComputeFixture gpu(true);
    for (auto size : {VkExtent2D{96, 54}, VkExtent2D{171, 95}}) {
        verify(gpu, argv, size);
        const auto stats = gpu.allocator.statistics();
        require(!gpu.errors && !stats.liveBuffers && !stats.liveImages, "Validation or screen lens teardown failed");
    }
    std::cout << "Screen lens Vulkan validation=0 resources=0\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
