#include "runtime/GameRuntime.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>
#include <stdexcept>

namespace azurerender {
namespace {
constexpr double fixed = 1.0 / 60.0;
}

RuntimeServiceRegistry& RuntimeSystemContext::services() const noexcept {
    return game.services();
}

RuntimeSystemContext GameRuntime::systemContext() {
    return {runtime_, input_, services_, *this, fixed};
}

GameRuntime::GameRuntime(RuntimeLifecycle& runtime) : runtime_(runtime) {}

GameRuntime::GameRuntime(RuntimeLifecycle& runtime, const SystemRegistry& registry,
                         const nlohmann::json& config) : runtime_(runtime) {
    if (!config.is_object() || !config.contains("schemaVersion") ||
        !config.at("schemaVersion").is_number_integer() || config.at("schemaVersion") != 1)
        throw std::invalid_argument("Unsupported runtime configuration");
    for (const auto& item : config.items())
        if (item.key() != "schemaVersion" && item.key() != "input" && item.key() != "systems")
            throw std::invalid_argument("Unknown runtime configuration field: " + item.key());
    input_.configure(config.at("input"));
    const auto& descriptions = config.at("systems");
    if (!descriptions.is_array() || descriptions.size() > 128)
        throw std::invalid_argument("Invalid system list");
    std::set<std::string> ids;
    for (const auto& description : descriptions) {
        if (!description.is_object()) throw std::invalid_argument("Invalid system descriptor");
        for (const auto& item : description.items())
            if (item.key() != "id" && item.key() != "config")
                throw std::invalid_argument("Unknown system descriptor field");
        const auto id = description.at("id").get<std::string>();
        if (!ids.insert(id).second) throw std::invalid_argument("Duplicate system instance: " + id);
        systems_.push_back(registry.create(id, description.value("config", nlohmann::json::object())));
    }
    auto context = systemContext();
    std::size_t initialized = 0;
    try {
        for (auto& system : systems_) {
            ++initialized;
            system->initialize(context);
        }
    } catch (...) {
        while (initialized) systems_[--initialized]->shutdown(context);
        throw;
    }
}

GameRuntime::~GameRuntime() {
    auto context = systemContext();
    for (auto it = systems_.rbegin(); it != systems_.rend(); ++it) (*it)->shutdown(context);
}

void GameRuntime::synchronizeSystemScene() {
    previousTransforms_.clear();
    interpolationReady_ = false;
    if (sceneReady_) input_.release();
    const auto revision = runtime_.sceneRevision();
    services_.sceneChanged();
    auto context = systemContext();
    for (auto& system : systems_) system->sceneChanged(context);
    sceneReady_ = true;
    sceneRevision_ = revision;
}

double GameRuntime::advance(double delta) {
    RuntimeServiceRegistry::Dispatch dispatch(services_);
    lastStepSamples_.clear();
    if (!std::isfinite(delta) || delta < 0) throw std::invalid_argument("Invalid game frame delta");
    if (runtime_.state() == RuntimeLifecycle::State::Paused) {
        accumulator_ = 0;
        if (!runtime_.stepPending()) {
            input_.release();
            return 0;
        }
        delta = fixed;
    }
    if (runtime_.state() != RuntimeLifecycle::State::Running &&
        runtime_.state() != RuntimeLifecycle::State::Paused) return 0;
    if (!sceneReady_ || sceneRevision_ != runtime_.sceneRevision()) {
        accumulator_ = 0;
        synchronizeSystemScene();
    }
    accumulator_ += std::min(delta, 0.25);
    double simulated = 0;
    for (unsigned count = 0; accumulator_ + 1e-12 >= fixed && count < 15; ++count) {
        const auto start = std::chrono::steady_clock::now();
        const auto elapsed = runtime_.beginFrame(fixed);
        if (sceneRevision_ != runtime_.sceneRevision()) synchronizeSystemScene();
        if (!elapsed) {
            accumulator_ = 0;
            break;
        }
        previousTransforms_.capture(runtime_);
        interpolationReady_ = true;
        services_.stepBegin(fixed);
        if (beforeStep_) beforeStep_(fixed);
        services_.systemsBegin();
        auto context = systemContext();
        for (auto& system : systems_) system->fixedStep(context);
        services_.stepEnd(fixed);
        input_.endStep();
        accumulator_ -= fixed;
        simulated += fixed;
        ++steps_;
        const auto duration = std::chrono::steady_clock::now() - start;
        const double milliseconds = std::chrono::duration<double, std::milli>(duration).count();
        simulationMilliseconds_ += milliseconds;
        lastStepSamples_.push_back(milliseconds);
    }
    return simulated;
}

float GameRuntime::renderAlpha() const {
    return runtime_.state() == RuntimeLifecycle::State::Running && interpolationReady_
        ? static_cast<float>(std::clamp(accumulator_ / fixed, 0.0, 1.0)) : 1;
}
} // namespace azurerender
