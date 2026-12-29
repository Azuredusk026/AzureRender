#include "runtime/SessionCalendar.hpp"

#include <ctime>
#include <stdexcept>
#include <utility>

namespace azurerender {
std::string SessionCalendar::systemDateTime() {
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &now) != 0) throw std::runtime_error("Local date unavailable");
#else
    if (!localtime_r(&now, &local)) throw std::runtime_error("Local date unavailable");
#endif
    char value[15]{};
    if (std::strftime(value, sizeof(value), "%Y%m%d%H%M%S", &local) != 14)
        throw std::runtime_error("Local date cannot be represented");
    return value;
}

void SessionCalendar::pin(std::string stamp) {
    if (stamp.size() != 14 || stamp.find_first_not_of("0123456789") != std::string::npos)
        throw std::invalid_argument("Expected local date and time as YYYYMMDDhhmmss");
    const int year = std::stoi(stamp.substr(0, 4));
    const int month = std::stoi(stamp.substr(4, 2));
    const int day = std::stoi(stamp.substr(6, 2));
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int days[] = {0, 31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!year || !month || month > 12 || !day || day > days[month] ||
        std::stoi(stamp.substr(8, 2)) > 23 || std::stoi(stamp.substr(10, 2)) > 59 ||
        std::stoi(stamp.substr(12, 2)) > 59)
        throw std::invalid_argument("Invalid local calendar value");
    stamp_ = std::move(stamp);
}
} // namespace azurerender
