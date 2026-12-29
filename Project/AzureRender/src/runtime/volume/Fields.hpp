#pragma once

#include "runtime/VolumeComponents.hpp"

namespace azurerender::volume {
using reflection::Json;
using reflection::property;
using reflection::Property;

// Versioned component fields are independent of both the legacy document
// version and the version of the projected C++ record.
template <class T>
void define(ComponentRegistry& registry, std::string label, std::vector<Property> fields,
            T RenderSettings::* projection = nullptr) {
    auto type = reflection::reflectedType<T>(T::kVolumeId, 1, std::move(fields));
    registerVolumeComponent<T>(
        registry, std::move(type), std::move(label),
        [](T& current, const T& target, float weight) { current.blendFrom(target, weight); }, projection);
}

template <class T, class Read, class Write>
Property scalar(std::string name, std::string label, double minimum, double maximum, Read read, Write write) {
    struct Number {
        float value;
    };
    auto field = property(std::move(name), std::move(label), &Number::value, minimum, maximum);
    field.read = [read](const void* source) { return Json(read(*static_cast<const T*>(source))); };
    field.write = [write, parse = std::move(field.write)](void* dest, const Json& value) {
        Number number{};
        parse(&number, value);
        write(*static_cast<T*>(dest), number.value);
    };
    field.validate = [assign = field.write](const Json& value) {
        T candidate{};
        assign(&candidate, value);
    };
    return field;
}

template <class T, std::size_t N>
Property channel(std::string name, std::string label, std::array<float, N> T::* member, std::size_t index,
                 double minimum, double maximum) {
    if (index >= N) throw std::invalid_argument("Volume channel exceeds field width");
    return scalar<T>(
        std::move(name), std::move(label), minimum, maximum,
        [member, index](const T& source) { return (source.*member)[index]; },
        [member, index](T& dest, float value) { (dest.*member)[index] = value; });
}

} // namespace azurerender::volume
