#pragma once
#include "reflection/Annotations.hpp"
#include <array>
#include <cstdint>
#include <string>

namespace azurerender::exploration {

AZURE_TYPE("azure.collectible", 1)
struct Collectible {
    AZURE_FIELD("Category", 0, 0)
    std::string category = "artifact";
    AZURE_FIELD("Collected", 0, 1)
    bool collected = false;
};

AZURE_TYPE("azure.door", 1)
struct Door {
    AZURE_FIELD("Required count", 1, 99)
    std::uint32_t requiredCount = 3;
    AZURE_FIELD("Open", 0, 1)
    bool open = false;
};

AZURE_TYPE("azure.checkpoint", 1)
struct Checkpoint {
    AZURE_FIELD("Activated", 0, 1)
    bool activated = false;
    AZURE_FIELD("Respawn position", -10000, 10000)
    std::array<float,3> position{};
};

AZURE_TYPE("azure.task-state", 1)
struct TaskState {
    AZURE_FIELD("Started", 0, 1)
    bool started = false;
    AZURE_FIELD("Collected count", 0, 99)
    std::uint32_t collected = 0;
    AZURE_FIELD("Door opened", 0, 1)
    bool doorOpened = false;
    AZURE_FIELD("Completed", 0, 1)
    bool completed = false;
};

} // namespace azurerender::exploration
