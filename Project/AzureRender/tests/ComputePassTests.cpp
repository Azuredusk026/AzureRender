#include "render/ComputePass.hpp"

#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool condition) {
    if (!condition) throw std::runtime_error("Compute pass contract failed");
}

template <class F> void expectInvalid(F operation) {
    try {
        operation();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Invalid compute input accepted");
}

void verifyPipelineCreation() {
    using namespace azurerender;
    rhi::NullRhi backend;
    std::vector<char> code(20);
    expectInvalid([&] { requireComputeShaderHeader(code, "test"); });
    const std::uint32_t magic = 0x07230203U;
    std::memcpy(code.data(), &magic, sizeof magic);
    requireComputeShaderHeader(code, "test");
    for (std::size_t bytes : {16U, 21U, 1024U * 1024U + 4U}) {
        auto invalid = code;
        invalid.resize(bytes);
        expectInvalid([&] { requireComputeShaderHeader(invalid, "test"); });
    }
    const auto layout = backend.createPipelineLayout(VK_NULL_HANDLE, nullptr);
    const auto count = [&](const char* name) {
        return std::count_if(backend.calls.begin(), backend.calls.end(),
                             [&](const auto& call) { return call.name == name; });
    };
    backend.shaderModuleFailureAfter = 0;
    try {
        (void)createComputePipelineFromCode(backend, layout, code);
        throw std::logic_error("Shader creation failure was ignored");
    } catch (const std::runtime_error&) {
        require(count("createComputePipeline") == 0 && count("destroyShaderModule") == 0);
    }
    expectInvalid([&] { (void)createComputePipelineFromCode(backend, layout, code, {{0, 1}, {0, 2}}); });
    require(count("createShaderModule") == 1 && count("destroyShaderModule") == 1);
    const auto pipeline = createComputePipelineFromCode(backend, layout, code, {{3, 17}});
    require(count("createShaderModule") == 2 && count("destroyShaderModule") == 2);
    require(backend.calls.back().name == "destroyShaderModule");
    require(backend.calls[backend.calls.size() - 2].detail.find("spec=3:17/") != std::string::npos);
    backend.destroyPipeline(pipeline);
    backend.destroyPipelineLayout(layout);
}
} // namespace

int main() try {
    using namespace azurerender;
    using namespace azurerender::rhi;

    ComputePass pass({64, 33, 8, 8, 1, true});
    const ComputeDispatchSize size = pass.dispatchSize();
    require(size == ComputeDispatchSize{8, 5, 1});
    constexpr auto largest = std::numeric_limits<std::uint32_t>::max();
    const ComputePass large({largest, largest, 8, largest, 1, true});
    require(large.dispatchSize() == ComputeDispatchSize{536870912, 1, 1});
    require(ComputePass({0, 1, 8, 8, 1, true}).dispatchSize() == ComputeDispatchSize{});
    require(ComputePass({1, 0, 8, 8, 1, true}).dispatchSize() == ComputeDispatchSize{});
    verifyPipelineCreation();

    NullCommandRecorder recorder;
    pass.record(recorder, reinterpret_cast<VkPipeline>(1), reinterpret_cast<VkPipelineLayout>(2),
                reinterpret_cast<VkDescriptorSet>(3));
    require(recorder.calls.size() == 3);
    require(recorder.calls[0].name == "bindComputePipeline");
    require(recorder.calls[1].name == "bindComputeDescriptorSet");
    require(recorder.calls[2].name == "dispatch");
    require(recorder.calls[2].detail == "8x5x1");

    ComputePass disabled({64, 33, 8, 8, 1, false});
    const ComputeDispatchSize disabledSize = disabled.dispatchSize();
    require(disabledSize == ComputeDispatchSize{});
    disabled.record(recorder, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE);
    require(recorder.calls.size() == 3);

    expectInvalid([] { ComputePass invalid({64, 33, 0, 8, 1, true}); });
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
