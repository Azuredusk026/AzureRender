#pragma once
#include "reflection/Annotations.hpp"
#include <array>
#include <cstdint>
#include <string>
namespace azurerender::game {
AZURE_TYPE("azure.rigid-body", 3)
struct RigidBody {
    AZURE_FIELD("Half extent", 0.01, 10000)
    std::array<float, 3> halfExtent{0.5F, 0.5F, 0.5F};
    AZURE_FIELD("Dynamic", 0, 1)
    bool dynamic = false;
    AZURE_FIELD("Kinematic", 0, 1)
    bool kinematic = false;
    AZURE_FIELD("Trigger", 0, 1)
    bool trigger = false;
    AZURE_FIELD("Collision shape", 0, 0)
    std::string shape = "box";
    AZURE_FIELD("Radius", 0.01, 10000)
    float radius = .5F;
    AZURE_FIELD("Capsule half height", 0.01, 10000)
    float halfHeight = .5F;
    AZURE_FIELD("Static collision mesh", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "model", "")
    std::string mesh;
    AZURE_FIELD("Dynamic mass kg (zero uses shape density)", 0, 100000)
    float mass = 0;
};
AZURE_TYPE("azure.hinge", 1)
struct Hinge {
    AZURE_FIELD("First body", 0, 0)
    AZURE_FIELD_REFERENCE("node", "", "")
    std::string bodyA;
    AZURE_FIELD("Second body", 0, 0)
    AZURE_FIELD_REFERENCE("node", "", "")
    std::string bodyB;
    AZURE_FIELD("First local anchor", -10000, 10000)
    std::array<float,3> anchorA{0,0,0};
    AZURE_FIELD("Second local anchor", -10000, 10000)
    std::array<float,3> anchorB{0,0,0};
    AZURE_FIELD("World hinge axis", -1, 1)
    std::array<float,3> axis{0,1,0};
    AZURE_FIELD("World reference normal", -1, 1)
    std::array<float,3> normal{1,0,0};
    AZURE_FIELD("Minimum angle degrees", -180, 0)
    float minimumAngle = -90;
    AZURE_FIELD("Maximum angle degrees", 0, 180)
    float maximumAngle = 90;
};
AZURE_TYPE("azure.character", 4)
struct Character {
    AZURE_FIELD("Speed", 0, 100)
    float speed = 4.0F;
    AZURE_FIELD("Sprint multiplier", 1, 4)
    float sprintMultiplier = 2.5F;
    AZURE_FIELD("Jump speed", 0, 100)
    float jumpSpeed = 5.0F;
    AZURE_FIELD("Radius", 0.01, 10)
    float radius = 0.3F;
    AZURE_FIELD("Half height", 0.01, 10)
    float halfHeight = 0.6F;
    AZURE_FIELD("Acceleration", 0.01, 1000)
    float acceleration = 24;
    AZURE_FIELD("Braking", 0.01, 1000)
    float braking = 32;
    AZURE_FIELD("Turn speed degrees", 0.01, 2000)
    float turnSpeed = 540;
    AZURE_FIELD("Maximum slope degrees", 1, 85)
    float maximumSlope = 45;
    AZURE_FIELD("Step height", 0, 2)
    float stepHeight = .3F;
    AZURE_FIELD("Capsule center offset", -10, 10)
    float centerOffset = 0;
    AZURE_FIELD("Model forward yaw degrees", -180, 180)
    float forwardYaw = 0;
    AZURE_FIELD("Player controlled", 0, 1)
    bool controlled = true;
    AZURE_FIELD("Input profile", 0, 0)
    std::string inputProfile = "default";
    AZURE_FIELD("Use movement blackboard and inertial controls", 0, 1)
    bool inertialMovement = false;
    AZURE_FIELD("Jump buffer seconds", 0, 0.5)
    float jumpBufferSeconds = .1F;
    AZURE_FIELD("Coyote time seconds", 0, 0.5)
    float coyoteSeconds = .1F;
    AZURE_FIELD("Air control", 0, 1)
    float airControl = 1;
    AZURE_FIELD("Air braking ratio", 0, 1)
    float airBraking = 1;
    AZURE_FIELD("Reversal deceleration ratio", 0.1, 10)
    float reversalRatio = 1;
    AZURE_FIELD("Controller mass kg", 1, 1000)
    float mass = 70;
    AZURE_FIELD("Maximum push force N", 0, 10000)
    float pushForce = 100;
};
AZURE_TYPE("azure.third-person-camera", 1)
struct ThirdPersonCamera {
    AZURE_FIELD("Follow target", 0, 0)
    AZURE_FIELD_REFERENCE("node", "", "selected-node")
    std::string target = "hero";
    AZURE_FIELD("Distance", 0.5, 30)
    float distance = 4;
    AZURE_FIELD("Minimum distance", 0.2, 30)
    float minimumDistance = 1;
    AZURE_FIELD("Maximum distance", 0.5, 50)
    float maximumDistance = 8;
    AZURE_FIELD("Shoulder offset", -3, 3)
    float shoulder = .25F;
    AZURE_FIELD("Target height", -3, 10)
    float targetHeight = 1;
    AZURE_FIELD("Minimum pitch degrees", -85, 85)
    float minimumPitch = -15;
    AZURE_FIELD("Maximum pitch degrees", -85, 85)
    float maximumPitch = 65;
    AZURE_FIELD("Sensitivity degrees per pixel", .001, 5)
    float sensitivity = .15F;
    AZURE_FIELD("Collision radius", .01, 2)
    float collisionRadius = .2F;
    AZURE_FIELD("Follow response", .01, 100)
    float response = 12;
    AZURE_FIELD("Boom recovery per second", 0, 100)
    float recoveryResponse = 0;
    AZURE_FIELD("Shoulder response per second", 0, 100)
    float shoulderResponse = 0;
    AZURE_FIELD("Sprint field of view increase degrees", 0, 30)
    float sprintFov = 0;
    AZURE_FIELD("Field of view response per second", 0, 100)
    float fovResponse = 0;
    AZURE_FIELD("Hidden at capsule clearance m", 0, 5)
    float fadeNear = 0;
    AZURE_FIELD("Visible at capsule clearance m", 0, 5)
    float fadeFar = 0;
};
AZURE_TYPE("azure.interactable", 1)
struct Interactable {
    AZURE_FIELD("Interaction range", .1, 20)
    float range = 2;
    AZURE_FIELD("Target offset", -10, 10)
    std::array<float,3> offset{0,1,0};
    AZURE_FIELD("Prompt", 0, 0)
    std::string prompt = "Interact";
    AZURE_FIELD("Enabled", 0, 1)
    bool enabled = true;
};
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
AZURE_TYPE("azure.script", 2)
struct Script {
    AZURE_FIELD("Asset", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "script", "")
    std::string asset;
    AZURE_FIELD("Enabled", 0, 1)
    bool enabled = true;
    AZURE_FIELD("Lua library set", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "lua-library-set", "")
    std::string librarySet;
};
AZURE_TYPE("azure.animator", 4)
struct Animator {
    AZURE_FIELD("Graph asset", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "animation", "")
    std::string asset;
    AZURE_FIELD("State", 0, 0)
    std::string state = "idle";
    AZURE_FIELD("Enabled", 0, 1)
    bool enabled = true;
    AZURE_FIELD("Locomotion driven", 0, 1)
    bool locomotion = false;
    AZURE_FIELD("Crossfade seconds", 0, 10)
    float crossfade = .18F;
    AZURE_FIELD("Walk reference speed", 0.01, 100)
    float referenceSpeed = 2;
    AZURE_FIELD("Initial clip time", 0, 600)
    float startTime = 0;
    AZURE_FIELD("Morph weight zero", 0, 1)
    float morph0 = 0;
    AZURE_FIELD("Morph weight one", 0, 1)
    float morph1 = 0;
    AZURE_FIELD("Morph overrides", 0, 0)
    std::string morphOverrides;
    AZURE_FIELD("Expression pose", 0, 0)
    std::string expression;
    AZURE_FIELD("Expression blend", 0, 1)
    float expressionWeight = 1;
    float playbackRate = 1;
    float locomotionSpeed = 0;
    AZURE_FIELD("Locomotion profile", 0, 0)
    std::string locomotionProfile = "default";
};
AZURE_TYPE("azure.audio-source", 1)
struct AudioSource {
    AZURE_FIELD("Audio asset", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "audio", "")
    std::string asset;
    AZURE_FIELD("Loop", 0, 1)
    bool loop = false;
    AZURE_FIELD("Autoplay", 0, 1)
    bool autoplay = false;
    AZURE_FIELD("Volume", 0, 1)
    float volume = 1.0F;
    AZURE_FIELD("Enabled", 0, 1)
    bool enabled = true;
    AZURE_FIELD("Gain fade (ms)", 0, 10000)
    std::uint32_t gainFadeMs = 0;
    AZURE_FIELD("Start offset", 0, 3.402823466e38)
    AZURE_FIELD_EDITOR("s", 3, false)
    float startOffsetSeconds = 0;
};
AZURE_TYPE("azure.game-ui", 1)
struct GameUiDocument {
    AZURE_FIELD("Document asset", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "ui", "")
    std::string asset;
    AZURE_FIELD("Enabled", 0, 1)
    bool enabled = true;
};
AZURE_TYPE("azure.screen-noise", 1)
struct ScreenNoise {
    AZURE_FIELD("Opacity", 0, 1)
    float opacity = 0;
    AZURE_FIELD("Instability", 0, 1)
    float unstable = 0;
    AZURE_FIELD("Instability timeline", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string instabilityTimeline;
};
AZURE_TYPE("azure.screen-frame-hold", 1)
struct ScreenFrameHold {
    AZURE_FIELD("Active", 0, 1)
    bool active = false;
};
AZURE_TYPE("azure.screen-blackout", 1)
struct ScreenBlackout {
    AZURE_FIELD("Ratio", 0, 1)
    float ratio = 0;
    AZURE_FIELD("Blind", 0, 1)
    bool blind = false;
    AZURE_FIELD("Ramp image", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string ramp;
    AZURE_FIELD("Timeline image", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string timeline;
    AZURE_FIELD("Instability", 0, 1)
    float unstable = 0;
    AZURE_FIELD("Length", 0, 1)
    float length = .2F;
    AZURE_FIELD("Dot scale", 1, 128)
    float dotScale = 15.F;
    AZURE_FIELD("Speed", 0, 128)
    float speed = 5.F;
    AZURE_FIELD("Blind top", 0, 128)
    float blindTop = 15.3F;
    AZURE_FIELD("Blind bottom", 0, 128)
    float blindBottom = 6.3F;
};
AZURE_TYPE("azure.screen-chromatic", 1)
struct ScreenChromatic {
    AZURE_FIELD("Ratio", 0, 1)
    float ratio = 0;
    AZURE_FIELD("Noise texture", 0, 0)
    std::string noise;
    AZURE_FIELD("Timeline texture", 0, 0)
    std::string timeline;
    AZURE_FIELD("Instability", 0, 1)
    float unstable = 0;
    AZURE_FIELD("Filament scale", 1, 128)
    float filamentScale = 5.F;
    AZURE_FIELD("Displacement", 0, 1)
    float rage = .075F;
};
AZURE_TYPE("azure.screen-move", 1)
struct ScreenMove {
    AZURE_FIELD("Ratio", 0, 1)
    float ratio = 0;
    AZURE_FIELD("Bands texture", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string bands;
    AZURE_FIELD("Instability texture", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string instability;
    AZURE_FIELD("Flow texture", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string flow;
    AZURE_FIELD("Timeline texture", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string timeline;
    AZURE_FIELD("Speed", 0, 128)
    float speed = .5F;
    AZURE_FIELD("Instability", 0, 1)
    float unstable = 0;
};
AZURE_TYPE("azure.screen-glitch", 1)
struct ScreenGlitch {
    AZURE_FIELD("Ratio", 0, 1)
    float ratio = 0;
    AZURE_FIELD("Camera active", 0, 1)
    bool cameraActive = false;
    AZURE_FIELD("Timeline texture", 0, 0)
    AZURE_FIELD_REFERENCE("asset", "texture", "")
    std::string timeline;
    AZURE_FIELD("Length", -1, 1)
    float length = -.2F;
    AZURE_FIELD("Dot scale", 1, 128)
    float dotScale = 18.27F;
    AZURE_FIELD("Speed", 0, 128)
    float speed = 12.F;
    AZURE_FIELD("Instability", 0, 1)
    float unstable = 0;
    AZURE_FIELD("Field of view", 1, 179)
    float fieldOfView = 35.F;
    AZURE_FIELD("Near plane", 0.001, 100)
    float nearPlane = .05F;
    AZURE_FIELD("Far plane", 1, 10000)
    float farPlane = 1000.F;
};
AZURE_TYPE("azure.scene-sampling", 1)
struct SceneSampling {
    AZURE_FIELD("Scene resolution percent", 35, 100)
    std::uint32_t scalePercent = 100;
};
AZURE_TYPE("azure.window-presentation", 1)
struct WindowPresentation {
    AZURE_FIELD("Window mode", 0, 1)
    std::uint32_t mode = 0;
    AZURE_FIELD("Window resolution", 0, 3)
    std::uint32_t resolution = 3;
    AZURE_FIELD("Always on top", 0, 1)
    bool alwaysOnTop = false;
    AZURE_FIELD("Apply requested settings", 0, 1)
    bool pending = false;
    AZURE_FIELD("Room language", 0, 7)
    std::uint32_t locale = 0;
    AZURE_FIELD("System menu title", 0, 0)
    std::string menuCaption;
    AZURE_FIELD("Focused frame rate", 10, 250)
    std::uint32_t activeFrameRate = 60;
    AZURE_FIELD("Unfocused frame rate", 10, 250)
    std::uint32_t inactiveFrameRate = 24;
    AZURE_FIELD("Screen sleep mode", 0, 1)
    std::uint32_t screenSleepMode = 0;
    AZURE_FIELD("Vertical sync", 0, 1)
    bool vsync = false;
};
} // namespace azurerender::game
