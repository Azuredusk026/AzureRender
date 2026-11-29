#include "app/HostValidationSession.hpp"

#include <chrono>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace azurerender {

HostValidationSession::HostValidationSession(
    std::unique_ptr<ObservationRegistry> observations, ValidationCallbacks callbacks)
    : observations_(std::move(observations)), service_(*observations_, std::move(callbacks)) {}

void HostValidationSession::loadScript(const std::filesystem::path& path) {
    std::ifstream file(path);
    nlohmann::json script;
    file >> script;
    service_.loadScript(script);
}

void HostValidationSession::listen(ValidationEndpoint endpoint, const std::filesystem::path& output) {
    transport_ = std::make_unique<ValidationTransport>(service_, std::move(endpoint));
    auto staging = output;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    staging += "." + std::to_string(transport_->port()) + "." + std::to_string(stamp) + ".publishing";
    if (!std::filesystem::create_directory(staging))
        throw std::runtime_error("Cannot reserve validation endpoint publication");
    const auto candidate = staging / "endpoint.json";
    try {
        std::ofstream file(candidate);
        file << nlohmann::json{{"schemaVersion", 1}, {"address", "127.0.0.1"}, {"port", transport_->port()}}.dump(2);
        file.close();
        if (!file) throw std::runtime_error("Cannot write validation endpoint");
        std::filesystem::rename(candidate, output);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(candidate, ignored);
        std::filesystem::remove(staging, ignored);
        throw;
    }
    std::error_code ignored;
    std::filesystem::remove(staging, ignored);
}

void HostValidationSession::stop() {
    if (transport_) transport_->stop();
    else service_.stop();
}

} // namespace azurerender
