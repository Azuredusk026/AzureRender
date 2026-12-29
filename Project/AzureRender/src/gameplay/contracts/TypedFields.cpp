#include "TypedFields.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>

namespace azurerender::gameplay {
namespace {
using Json = nlohmann::json;
constexpr double exactInteger = 9007199254740991.0;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

double finiteValue(const Json& value, bool integer, const std::string& id) {
    require(value.is_number(), "Expected a number for " + id);
    const auto result = value.get<double>();
    require(std::isfinite(result), "Non-finite number for " + id);
    if (integer) require(value.is_number_integer() && std::abs(result) <= exactInteger,
                         "Expected an exact integer for " + id);
    return result;
}

Field parseField(const Json& item, bool requireDefaults) {
    static const std::map<std::string, FieldKind> kinds{
        {"boolean",FieldKind::Boolean}, {"integer",FieldKind::Integer},
        {"number",FieldKind::Number}, {"string",FieldKind::String}};
    require(item.is_object(), "Expected a field descriptor");
    Field field;
    field.id = item.at("id").get<std::string>();
    field.label = item.value("label",field.id);
    require(identifier(field.id) && !field.label.empty() && field.label.size() <= 128 &&
            field.label.find('\0') == std::string::npos, "Invalid field id or label");
    const auto found = kinds.find(item.at("type").get<std::string>());
    require(found != kinds.end(), "Unknown type for " + field.id);
    field.kind = found->second;
    std::set<std::string> keys{"id","label","type","default"};
    if (field.kind == FieldKind::Number || field.kind == FieldKind::Integer) {
        keys.insert({"minimum","maximum"});
        const bool integer = field.kind == FieldKind::Integer;
        if (item.contains("minimum")) field.minimum = finiteValue(item.at("minimum"),integer,field.id);
        if (item.contains("maximum")) field.maximum = finiteValue(item.at("maximum"),integer,field.id);
        require(!field.minimum || !field.maximum || *field.minimum <= *field.maximum,
                "Reversed range for " + field.id);
    } else if (field.kind == FieldKind::String) {
        keys.insert({"minBytes","maxBytes","enum"});
        for (const auto* name : {"minBytes","maxBytes"}) {
            if (!item.contains(name)) continue;
            const auto n = finiteValue(item.at(name),true,field.id);
            require(n >= 0 && n <= 4096, "Invalid byte limit for " + field.id);
        }
        field.minBytes = item.value("minBytes",field.minBytes);
        field.maxBytes = item.value("maxBytes",field.maxBytes);
        require(field.minBytes <= field.maxBytes, "Reversed byte limits for " + field.id);
        if (item.contains("enum")) {
            const auto& list = item.at("enum");
            require(list.is_array() && !list.empty() && list.size() <= 128, "Invalid enum for " + field.id);
            std::set<std::string> unique;
            for (const auto& choice : list) {
                field.validate(choice);
                require(unique.insert(choice.get<std::string>()).second, "Duplicate option for " + field.id);
            }
            field.options = list.get<std::vector<std::string>>();
        }
    }
    for (const auto& [key,value] : item.items())
        require(keys.count(key) > 0, "Unsupported constraint " + key + " on " + field.id);
    if (requireDefaults || item.contains("default")) {
        field.initial = item.at("default");
        field.validate(field.initial);
    }
    return field;
}
} // namespace

bool identifier(std::string_view id) noexcept {
    constexpr auto allowed = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
    return !id.empty() && id.size() <= 96 && id.find_first_not_of(allowed) == id.npos;
}

void Field::validate(const Json& value) const {
    switch (kind) {
    case FieldKind::Boolean:
        require(value.is_boolean(), "Expected a boolean for " + id);
        break;
    case FieldKind::Integer:
    case FieldKind::Number: {
        const auto n = finiteValue(value,kind == FieldKind::Integer,id);
        require((!minimum || n >= *minimum) && (!maximum || n <= *maximum), "Out of range: " + id);
        break;
    }
    case FieldKind::String: {
        require(value.is_string(), "Expected a string for " + id);
        const auto& s = value.get_ref<const std::string&>();
        require(s.size() >= minBytes && s.size() <= maxBytes && s.find('\0') == s.npos,
                "Invalid string for " + id);
        require(options.empty() || std::find(options.begin(),options.end(),s) != options.end(),
                "Not an allowed option: " + id);
        break;
    }
    }
}

TypedFields::TypedFields(const Json& fields, bool requireDefaults) {
    require(fields.is_array() && fields.size() <= 128, "Expected at most 128 typed fields");
    std::set<std::string> ids;
    for (const auto& item : fields) {
        auto field = parseField(item,requireDefaults);
        require(ids.insert(field.id).second, "Duplicate field: " + field.id);
        entries_.push_back(std::move(field));
    }
}

const Field& TypedFields::at(const std::string& id) const {
    const auto it = std::find_if(entries_.begin(),entries_.end(),[&](const auto& field){ return field.id == id; });
    if (it == entries_.end()) throw std::invalid_argument("Unknown field: " + id);
    return *it;
}

Json TypedFields::defaults() const {
    auto result = Json::object();
    for (const auto& field : entries_) {
        if (field.initial.is_null()) throw std::logic_error("No default for " + field.id);
        result[field.id] = field.initial;
    }
    return result;
}

void TypedFields::validate(const Json& values) const {
    require(values.is_object(), "Expected a typed record");
    for (const auto& field : entries_) {
        require(values.contains(field.id), "Missing field: " + field.id);
        field.validate(values.at(field.id));
    }
    require(values.size() == entries_.size(), "Unexpected field in typed record");
}

} // namespace azurerender::gameplay
