#pragma once

#include "runtime/IRuntimeService.hpp"

#include <string>
#include <utility>

namespace azurerender {

// Calendar pins belong to a session, not a level or a fixed-step count.
class SessionCalendar final : public IRuntimeService {
public:
    SessionCalendar() = default;
    explicit SessionCalendar(std::string stamp) { pin(std::move(stamp)); }
    [[nodiscard]] static std::string systemDateTime();
    [[nodiscard]] std::string localDateTime() const {
        return pinned() ? stamp_ : systemDateTime();
    }
    [[nodiscard]] bool pinned() const noexcept { return !stamp_.empty(); }
    void pin(std::string stamp);
    void useSystemDateTime() noexcept { stamp_.clear(); }

private:
    std::string stamp_;
};
} // namespace azurerender
