#pragma once

#include "validation/ValidationTransport.hpp"

#include <filesystem>
#include <memory>

namespace azurerender {

class HostValidationSession final {
public:
    HostValidationSession(std::unique_ptr<ObservationRegistry> observations, ValidationCallbacks callbacks);

    ObservationRegistry& observations() { return *observations_; }
    void loadScript(const std::filesystem::path& path);
    void listen(ValidationEndpoint endpoint, const std::filesystem::path& output);
    void pump(std::uint64_t frame) { service_.pump(frame); }
    bool complete() const { return service_.complete(); }
    nlohmann::json report() const { return service_.report(); }
    void stop();

private:
    std::unique_ptr<ObservationRegistry> observations_;
    ValidationService service_;
    std::unique_ptr<ValidationTransport> transport_;
};

} // namespace azurerender
