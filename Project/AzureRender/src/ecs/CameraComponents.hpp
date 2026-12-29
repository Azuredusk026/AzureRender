#pragma once
#include "reflection/Annotations.hpp"
#include <cstdint>
#include <string>
namespace azurerender::game {
AZURE_TYPE("azure.camera", 2)
struct GameCamera {
    AZURE_FIELD("Enabled", 0, 1)
    bool enabled = true;
    AZURE_FIELD("Priority", 0, 1000)
    std::uint32_t priority = 0;
    AZURE_FIELD("Orthographic", 0, 1)
    bool orthographic = false;
    AZURE_FIELD("Vertical field of view", 1, 179)
    float fieldOfView = 60.F;
    AZURE_FIELD("Orthographic height", 0.001, 100000)
    float orthographicHeight = 10.F;
    AZURE_FIELD("Near plane", 0.001, 10000)
    float nearPlane = .1F;
    AZURE_FIELD("Far plane", 0.002, 100000)
    float farPlane = 1000.F;
    AZURE_FIELD("水平投影偏移", -2, 2)
    AZURE_FIELD_EDITOR("NDC", 8, true)
    float projectionOffsetX = 0;
    AZURE_FIELD("垂直投影偏移", -2, 2)
    AZURE_FIELD_EDITOR("NDC", 8, true)
    float projectionOffsetY = 0;
};

// Scene data names a target. The view owner resolves its live handle.
AZURE_TYPE("azure.camera-output", 1)
struct CameraOutput {
    AZURE_FIELD("输出方式", 0, 0)
    std::string renderType = "base";
    AZURE_FIELD("渲染器", 0, 0)
    std::string rendererId;
    AZURE_FIELD("纹理目标名", 0, 0)
    std::string target;
    AZURE_FIELD("主相机", 0, 0)
    AZURE_FIELD_REFERENCE("node", "", "")
    std::string baseCamera;
    AZURE_FIELD("输入相机", 0, 0)
    AZURE_FIELD_REFERENCE("node", "", "")
    std::string inputCamera;
    AZURE_FIELD("体积层掩码", 0, 4294967295)
    std::uint32_t volumeMask = UINT32_MAX;
};
}
