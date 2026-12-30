#include "runtime/camera/CameraRegistry.hpp"
#include "render/CameraViewValidation.hpp"

#include <algorithm>
#include <queue>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Request = CameraRenderRequest;
using Type = CameraRenderType;

int precedence(RenderCameraSource source) noexcept {
    switch (source) {
    case RenderCameraSource::SceneView: return 3;
    case RenderCameraSource::Diagnostic: return 2;
    case RenderCameraSource::GameCamera: return 1;
    case RenderCameraSource::Fallback: return 0;
    }
    return 0;
}

int phase(Type type) {
    switch (type) {
    case Type::TargetTexture: return 0;
    case Type::Base: return 1;
    case Type::Overlay: return 2;
    }
    throw std::invalid_argument("Unknown camera render type");
}

struct Node {
    const Request* request;
    std::vector<Node*> inputs, outputs;
    std::size_t pending = 0;
};

// Independent targets prefer higher priority. Overlays paint in ascending
// order so that the highest priority layer is visible on top.
bool later(const Node* left, const Node* right) {
    const auto& a = *left->request;
    const auto& b = *right->request;
    if (a.renderType != b.renderType) return phase(a.renderType) > phase(b.renderType);
    if (a.priority != b.priority)
        return a.renderType == Type::Overlay ? a.priority > b.priority : a.priority < b.priority;
    return a.cameraId > b.cameraId;
}

[[noreturn]] void reportCycle(const Node* blocked) {
    // Follow remaining producers, excluding downstream consumers from the error.
    std::map<const Node*, std::size_t> seen;
    std::vector<const Node*> path;
    while (seen.emplace(blocked, path.size()).second) {
        path.push_back(blocked);
        blocked = *std::find_if(blocked->inputs.begin(), blocked->inputs.end(),
                                [](const Node* input) { return input->pending != 0; });
    }
    std::string message = "Camera dependency cycle: ";
    for (auto i = seen.at(blocked); i < path.size(); ++i) message += path[i]->request->cameraId + " -> ";
    throw std::invalid_argument(message + blocked->request->cameraId);
}
} // namespace

const CameraRenderRequest* CameraStack::base() const & noexcept {
    for (const auto& request : ordered) if (request.renderType == Type::Base) return &request;
    return nullptr;
}

bool CameraRegistry::prefersBase(const Request& a, const Request& b) noexcept {
    if (a.camera.source != b.camera.source) return precedence(a.camera.source) > precedence(b.camera.source);
    return a.priority == b.priority ? a.cameraId < b.cameraId : a.priority > b.priority;
}

void CameraRegistry::submit(Request request) {
    const auto id = request.cameraId;
    (void)phase(request.renderType);
    if (id.empty()) throw std::invalid_argument("Empty camera id");
    if ((request.renderType == Type::TargetTexture) != (request.targetHandle != 0))
        throw std::invalid_argument(id + ": invalid camera target handle");
    if (request.renderType != Type::Overlay && !request.baseCamera.empty())
        throw std::invalid_argument(id + ": only an overlay can name a base camera");
    if (!cameras_.try_emplace(id, std::move(request)).second)
        throw std::invalid_argument("Duplicate camera id: " + id);
}

void CameraRegistry::registerSource(const ICameraSource& source) {
    CameraRegistry batch;
    source.collect([&](Request request) {
        if (cameras_.count(request.cameraId))
            throw std::invalid_argument("Duplicate camera id: " + request.cameraId);
        batch.submit(std::move(request));
    });
    cameras_.merge(batch.cameras_);
}

const CameraRenderRequest* CameraRegistry::primary() const & noexcept {
    const Request* selected = nullptr;
    for (const auto& [id, camera] : cameras_)
        if (camera.renderType == Type::Base && (!selected || prefersBase(camera, *selected))) selected = &camera;
    return selected;
}

CameraStack CameraRegistry::resolve() const {
    const auto* selected = primary();

    std::map<CameraId, Node> nodes;
    std::map<std::uint64_t, CameraId> targets;
    for (const auto& [id, request] : cameras_) {
        if (request.renderType == Type::Base && &request != selected) continue;
        if (request.renderType == Type::Overlay) {
            if (!selected) throw std::invalid_argument(id + ": overlay has no base camera");
            if (!request.baseCamera.empty()) {
                const auto parent = cameras_.find(request.baseCamera);
                if (parent == cameras_.end() || parent->second.renderType != Type::Base)
                    throw std::invalid_argument(id + ": invalid base camera " + request.baseCamera);
                if (&parent->second != selected) continue;
            }
        }
        if (request.targetHandle) {
            const auto [it, unique] = targets.emplace(request.targetHandle, id);
            if (!unique) throw std::invalid_argument(id + ": camera target also written by " + it->second);
        }
        validateCameraView(request.camera.view, 1.F);
        nodes.emplace(id, Node{&request, {}, {}, 0});
    }

    std::priority_queue<Node*, std::vector<Node*>, decltype(&later)> ready(later);
    for (auto& [id, consumer] : nodes) {
        const auto connect = [&](const CameraId& input) {
            const auto found = nodes.find(input);
            if (found == nodes.end()) throw std::invalid_argument(id + ": missing active camera " + input);
            auto& producer = found->second;
            if (phase(producer.request->renderType) > phase(consumer.request->renderType))
                throw std::invalid_argument(id + ": camera phase inversion from " + input);
            if (std::find(consumer.inputs.begin(), consumer.inputs.end(), &producer) != consumer.inputs.end()) return;
            consumer.inputs.push_back(&producer);
            producer.outputs.push_back(&consumer);
            ++consumer.pending;
        };
        if (consumer.request->renderType == Type::Overlay) connect(selected->cameraId);
        for (const auto& input : consumer.request->dependsOn) connect(input);
        if (!consumer.pending) ready.push(&consumer);
    }
    CameraStack result;
    result.ordered.reserve(nodes.size());
    while (!ready.empty()) {
        auto* node = ready.top();
        ready.pop();
        result.ordered.push_back(*node->request);
        if (node->request->renderType == Type::Overlay) result.ordered.back().baseCamera = selected->cameraId;
        for (auto* consumer : node->outputs) if (--consumer->pending == 0) ready.push(consumer);
    }
    for (const auto& [id, node] : nodes) if (node.pending) reportCycle(&node);
    return result;
}
} // namespace azurerender
