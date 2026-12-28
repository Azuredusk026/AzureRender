#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender::lua_data {
using Json = nlohmann::json;
inline constexpr std::size_t dataBudget=4*1024*1024;
inline constexpr std::size_t dataValues=262144;
// Root tables share their original budget. A manifest explicitly opts into
// the extra allowance by listing data-only modules with the same file limit.
inline constexpr std::size_t moduleBudget=32*1024*1024;
inline constexpr std::size_t moduleValues=1048576;

// The DOM parser converts overflowing integer literals to doubles. The SAX
// interface retains the original token and lets us bound depth before allocation.
template<class Integer>
struct DatasetReader final : nlohmann::json_sax<Json> {
    explicit DatasetReader(std::size_t& budget) : remaining(budget) {}
    Json document;
    std::size_t& remaining;
    std::vector<Json*> stack;
    std::string field;

    Json& append(Json value) {
        if(stack.size()>32)throw std::invalid_argument("Lua data nesting exceeds 32");
        if(!remaining)throw std::invalid_argument("Lua data value budget exceeded");
        --remaining;
        if(stack.empty())return document=std::move(value);
        auto& parent=*stack.back();
        if(parent.is_object())return parent[field]=std::move(value);
        parent.push_back(std::move(value));
        return parent.back();
    }
    bool key(string_t& name) override {
        if(stack.back()->contains(name))throw std::invalid_argument("Duplicate Lua data key");
        field=std::move(name);
        return true;
    }
    bool start_object(std::size_t) override {stack.push_back(&append(Json::object()));return true;}
    bool start_array(std::size_t) override {stack.push_back(&append(Json::array()));return true;}
    bool end_object() override {stack.pop_back();return true;}
    bool end_array() override {stack.pop_back();return true;}
    bool null() override {throw std::invalid_argument("Lua data cannot contain null");}
    bool binary(binary_t&) override {throw std::invalid_argument("Lua data cannot contain binary");}
    bool boolean(bool value) override {append(value);return true;}
    bool string(string_t& value) override {append(std::move(value));return true;}
    bool number_integer(number_integer_t value) override {append(value);return true;}
    bool number_unsigned(number_unsigned_t value) override {
        if(value>static_cast<number_unsigned_t>((std::numeric_limits<Integer>::max)()))
            throw std::invalid_argument("Lua data integer out of range");
        append(value);
        return true;
    }
    bool number_float(number_float_t value,const string_t& token) override {
        if(token.find_first_of(".eE")==string_t::npos)
            throw std::invalid_argument("Lua data integer out of range");
        if(!std::isfinite(value))throw std::invalid_argument("Lua data requires a finite number");
        append(value);
        return true;
    }
    bool parse_error(std::size_t,const std::string&,const nlohmann::json::exception& failure) override {
        throw std::invalid_argument(failure.what());
    }
};

template<class Integer = std::int64_t>
Json parseDataset(const std::string& bytes,std::size_t& remaining) {
    DatasetReader<Integer> reader(remaining);
    if(!Json::sax_parse(bytes,&reader))throw std::invalid_argument("Invalid Lua data JSON");
    auto& document=reader.document;
    if(!document.is_object() || document.size()!=2 || !document.contains("schemaVersion")
        || !document.at("schemaVersion").is_number_integer() || document.at("schemaVersion")!=1
        || !document.contains("value") || !document.at("value").is_structured())
        throw std::invalid_argument("Expected Lua data version 1 with an object or array value");
    return std::move(document.at("value"));
}

// A module may append rows or contribute keys. It cannot replace a scalar,
// change a collection's kind, or shadow a sibling. The caller owns a fresh
// candidate and publishes it only after the entire set has been validated.
inline void mergeModule(Json& root, Json module) {
    if (!root.is_object() || !module.is_object() || module.empty())
        throw std::invalid_argument("Lua modules require a root object and a nonempty object of collections");
    for (auto& [field, collection] : module.items()) {
        if (!collection.is_structured()) throw std::invalid_argument("Expected a collection in module: "+field);
        if (!root.contains(field)) {
            root[field]=std::move(collection);
            continue;
        }
        auto& target=root.at(field);
        if (target.type()!=collection.type()) throw std::invalid_argument("Inconsistent module field: "+field);
        if (target.is_array()) {
            for (auto& row : collection) target.push_back(std::move(row));
        } else {
            for (auto& [key, value] : collection.items()) {
                if (target.contains(key)) throw std::invalid_argument("Duplicate module key: "+field+"."+key);
                target[key]=std::move(value);
            }
        }
    }
}

struct ModuleBudget {
    std::size_t bytes=moduleBudget;
    std::size_t values=moduleValues;

    template<class Integer = std::int64_t>
    Json decode(const std::string& data) {
        if (data.size()>dataBudget || data.size()>bytes)
            throw std::invalid_argument("Lua module byte budget exceeded");
        bytes -= data.size();
        auto remaining=(std::min)(dataValues,values);
        const auto initial=remaining;
        Json module=parseDataset<Integer>(data,remaining);
        values -= initial-remaining;
        return module;
    }
};
} // namespace azurerender::lua_data
