#pragma once

namespace azurerender::ecs {

struct LightControlComponent {
    static constexpr const char* kTypeId = "azure.light-control";
    bool enabled = true;
};

}
