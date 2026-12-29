#pragma once

#include <nlohmann/json.hpp>

namespace azurerender::narrative::checkpoint {
using Json=nlohmann::json;
inline constexpr int StoryVersion=1;
inline constexpr int GameplayVersion=1;

// These shallow checks are shared by restore and slot replacement. Restoring
// then validates every value against the current program and its bindings.
inline bool version(const Json& record,int expected) {
    return record.is_object() && record.contains("version") && record.at("version").is_number_integer() &&
           record.at("version")==expected;
}

inline bool story(const Json& record) {
    return version(record,StoryVersion) && record.size()==8 &&
           record.contains("program") && record.at("program").is_string() &&
           record.contains("revision") && record.at("revision").is_number_integer() &&
           record.contains("board") && record.at("board").is_object() &&
           record.contains("frames") && record.at("frames").is_array() && !record.at("frames").empty() &&
           record.contains("finished") && record.at("finished").is_boolean() &&
           record.contains("resultType") && record.at("resultType").is_string() &&
           record.contains("result") && record.at("result").is_object();
}

inline bool gameplay(const Json& record) {
    return version(record,GameplayVersion) && record.size()==5 && record.contains("story") &&
           story(record.at("story")) &&
           record.contains("signals") && record.at("signals").is_array() &&
           record.contains("invocations") && record.at("invocations").is_array() &&
           record.contains("work") && record.at("work").is_array();
}
} // namespace azurerender::narrative::checkpoint
