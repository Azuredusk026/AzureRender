#include "app/HostValidationSession.hpp"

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
    std::ofstream file(output);
    file << nlohmann::json{{"schemaVersion", 1}, {"address", "127.0.0.1"}, {"port", transport_->port()}}.dump(2);
    if (!file) throw std::runtime_error("Cannot write validation endpoint");
}

void HostValidationSession::stop() {
    if (transport_) transport_->stop();
    else service_.stop();
}

} // namespace azurerender
