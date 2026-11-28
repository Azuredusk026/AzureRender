#include "render/RenderGraphBlackboard.hpp"

#include <stdexcept>
#include <string>

namespace {
template<class Exception, class Action>
void expectFailure(Action action) {
    try { action(); }
    catch (const Exception&) { return; }
    throw std::runtime_error("Expected blackboard diagnostic");
}
}

int main() {
    using namespace azurerender;
    constexpr RenderGraphKey<unsigned> skyLut{"sky.lut"};
    constexpr RenderGraphKey<std::string> wrongType{"sky.lut"};
    constexpr RenderGraphKey<unsigned> empty{""};

    RenderGraphBlackboard mainView, captureView;
    mainView.publish(skyLut, 7U);
    if (captureView.find(skyLut)) return 1;
    captureView.publish(skyLut, 11U);
    if (!mainView.find(skyLut) || *mainView.find(skyLut) != 7) return 2;
    if (!captureView.find(skyLut) || *captureView.find(skyLut) != 11) return 3;
    expectFailure<std::logic_error>([&] { (void)mainView.find(wrongType); });
    expectFailure<std::invalid_argument>([&] { mainView.publish(skyLut, 9U); });
    expectFailure<std::invalid_argument>([&] { mainView.publish(empty, 9U); });
    return 0;
}
