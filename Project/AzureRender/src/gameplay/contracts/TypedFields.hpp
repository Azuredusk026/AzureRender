#pragma once

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace azurerender::gameplay {

bool identifier(std::string_view id) noexcept;

enum class FieldKind { Boolean, Integer, Number, String };

struct Field {
    std::string id, label;
    FieldKind kind{};
    nlohmann::json initial;
    std::optional<double> minimum, maximum;
    std::size_t minBytes = 0, maxBytes = 4096;
    std::vector<std::string> options;
    void validate(const nlohmann::json& value) const;
};

// Closed records. Empty schemas accept {}. Field order is presentation order.
class TypedFields final {
public:
    TypedFields() = default;
    explicit TypedFields(const nlohmann::json& fields, bool requireDefaults = true);
    const auto& entries() const noexcept { return entries_; }
    const Field& at(const std::string& id) const;
    nlohmann::json defaults() const;
    void validate(const nlohmann::json& values) const;
private:
    std::vector<Field> entries_;
};

} // namespace azurerender::gameplay
