#include "render/features/strands/StrandFrame.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <cstring>
#include <iostream>

namespace {
using namespace azurerender;
using namespace azurerender::strands;

void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
struct Chain { Vec4 middle, tip, previousMiddle, previousTip; };
using Chains = std::array<Chain, 3>;

float distance(const Vec4& a, const Vec4& b) {
    return std::hypot(a[0]-b[0], a[1]-b[1], a[2]-b[2]);
}

class Solver {
    test::VulkanComputeFixture& host;
    FeatureBuffer data, params;
    FeatureBuffer states[2];
    FeatureBindings bindings;
    FeatureComputeKernel solver;
    History history;
public:
    Solver(test::VulkanComputeFixture& gpu, const std::string& path)
        : host(gpu), data(gpu.allocator, sizeof(Anchor)*3, true), params(gpu.allocator, sizeof(Parameters), true),
          states{{gpu.allocator, sizeof(Chains), true}, {gpu.allocator, sizeof(Chains), true}},
          bindings(*gpu.backend, {
              {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
              {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
              {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
              {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}}, 2, {}),
          solver(*gpu.backend, path + "/strand_guide.comp.spv", bindings.layout(), 1) {
        const Anchor anchors[] = {
            {{0,0,0,1}, {0,0,1,0}, {0,0,1,0}},
            {{.8F,0,0,1}, {0,0,1,0}, {0,0,1,0}},
            {{0,0,0,1}, {0,0,-1,0}, {0,0,-1,0}}};
        std::memcpy(data.value().mapped, anchors, sizeof(anchors));
        host.allocator.flush(data.value(), 0, sizeof(anchors));
        for (unsigned i=0; i<2; ++i) {
            bindings.buffer(i, 1, data.value());
            bindings.buffer(i, 2, states[1-i].value());
            bindings.buffer(i, 3, states[i].value());
            bindings.buffer(i, 4, params.value());
        }
    }

    Chains evaluate(double t, float wind = 0, float brush = 0, float x = 0) {
        Parameters p{};
        p.vp = p.model = scene::identityMatrix();
        p.model[12] = x;
        const auto step = advance(history, t, 1, p.model);
        p.previous = step.reset ? p.model : history.model;
        p.eyeTime = {0,0,3,static_cast<float>(t)};
        p.viewport = {1600,900,16.F/9,900};
        p.size[0] = .14F;
        p.scattering[3] = .5F;
        p.wind = {wind,0,0,.2F};
        p.brush = {.465F,.5F,brush,0};
        p.selection = {3,4,0,step.steps};
        p.simulation = {step.reset ? 1.F : 0.F,static_cast<float>(step.next.time),0,0};
        std::memcpy(params.value().mapped, &p, sizeof(p));
        host.allocator.flush(params.value(), 0, sizeof(p));
        const auto next = step.next.buffer;
        const auto& output = states[next].value();
        host.submit([&](auto& cmd, VkCommandBuffer) {
            for (const auto& state : states) {
                cmd.bufferBarrier({state.value().buffer, 0, sizeof(Chains),
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                    VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
            }
            solver.dispatchNoPush(cmd, 0, bindings.set(next), 1, 1);
            cmd.bufferBarrier({output.buffer, 0, sizeof(Chains), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
        });
        history = step.next;
        host.allocator.invalidate(output, 0, sizeof(Chains));
        Chains result{};
        std::memcpy(result.data(), output.mapped, sizeof(Chains));
        for (std::size_t i=0; i<result.size(); ++i) {
            const auto& link = result[i];
            check(std::abs(distance(link.middle,{})-.5F) < 2.e-5F &&
                  std::abs(distance(link.tip,link.middle)-.5F) < 2.e-5F, "Unstable segment length");
            const float sign = i==2 ? -1.F : 1.F;
            check(link.middle[2]*sign > 0 && (link.tip[2]-link.middle[2])*sign > 0, "Fold below skin");
        }
        return result;
    }
};

void exercise(Solver& gpu) {
    const auto rest = gpu.evaluate(0.);
    const auto drift = gpu.evaluate(1./60.,0,0,.01F);
    check(drift[0].tip[0] < -.01F, "Moving root has no inertia");
    const auto reset = gpu.evaluate(.8);
    check(distance(reset[0].tip, rest[0].tip)<.00001F, "Retained stale velocity");
    const auto touch = gpu.evaluate(.85, 0, 1);
    check(touch[0].tip[0] > .16F && std::abs(touch[1].tip[0]) < .001F &&
          std::abs(touch[2].tip[0]) < .001F, "Brush missed, jumped, or touched back faces");
    const auto paused = gpu.evaluate(.85, 2, 0);
    check(distance(touch[0].tip,paused[0].tip)<1.e-6F, "Motion when time is paused");
    Chains released{};
    for (int i=1;i<=60;++i) released=gpu.evaluate(.85+i/60.);
    check(std::abs(released[0].tip[0])<.01F, "Brush did not settle");
    std::cout << "Stroke displacement and residual " << touch[0].tip[0] << " " << released[0].tip[0] << '\n';

    Chains at120{};
    for (int rate : {120,60,30}) {
        gpu.evaluate(0.);
        Chains last{};
        for (int i=1;i<=rate;++i) last=gpu.evaluate(double(i)/rate, 1.35F, i<=rate/2 ? 1.F : 0.F);
        if (rate==120) at120=last;
        float delta=0;
        for (int i=0;i<3;++i) delta=std::max(delta,distance(last[i].tip,at120[i].tip));
        check(std::abs(last[1].tip[0])>.04F && delta<.0001F, "Wind missing or varying with frame rate");
        std::cout << "Rate " << rate << ", wind " << last[1].tip[0] << ", tip error " << delta << '\n';
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        check(argc==2, "Expected shader directory");
        azurerender::test::VulkanComputeFixture host(true);
        { Solver solver(host,argv[1]); exercise(solver); }
        host.close();
        check(!host.errors,"Vulkan validation failed");
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
