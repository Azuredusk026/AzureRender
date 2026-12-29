#include "scripting/GeneratedBindings.hpp"
#include <cmath>
#include <stdexcept>
#include <string_view>
namespace azurerender {
namespace {
void value(const nlohmann::json& input,unsigned depth=0,bool record=false) {
    if(depth>16)throw std::invalid_argument("Script value nesting exceeds limit");
    if(input.is_number()) {
        if(!std::isfinite(input.get<double>()))throw std::invalid_argument("Script number must be finite");
    } else if(input.is_array()) {
        if(input.size()>1024)throw std::invalid_argument("Script array exceeds limit");
        for(const auto& entry:input)value(entry,depth+1,record);
    } else if(record && input.is_object()) {
        if(input.size()>1024)throw std::invalid_argument("Script record exceeds limit");
        for(const auto& [key,child]:input.items()) {
            if(key.empty() || key.size()>256 || key.find('\0')!=key.npos)
                throw std::invalid_argument("Invalid script record key");
            value(child,depth+1,true);
        }
    } else if(!input.is_boolean() && !input.is_string())
        throw std::invalid_argument("Script values require a scalar or dense array");
}
}
void validateScriptValue(const nlohmann::json& input) {
    value(input);
}
void validateScriptRecord(const nlohmann::json& record) {
    if(!record.is_object())throw std::invalid_argument("Expected a script record");
    value(record,0,true);
    if(record.dump().size()>1024*1024)throw std::invalid_argument("Script record exceeds one MiB");
}
const BindingDescriptor& scriptBinding(const std::string& name) {
    for(const auto& binding:kScriptBindings)if(name==binding.name)return binding;
    throw std::invalid_argument("Unknown script binding: "+name);
}
void validateScriptArguments(const BindingDescriptor& binding,const nlohmann::json& args) {
    if(!args.is_array() || args.size()!=binding.arity)throw std::invalid_argument("Script binding arity mismatch");
    for(std::size_t i=0;i<args.size();++i) {
        const std::string_view type=binding.parameterTypes[i];const auto& arg=args[i];
        if((type=="string" && !arg.is_string()) || (type=="boolean" && !arg.is_boolean()) ||
           (type=="number" && !arg.is_number()) || (type=="array" && !arg.is_array()))
            throw std::invalid_argument("Script binding parameter type mismatch");
        if(type=="record")validateScriptRecord(arg);
        else validateScriptValue(arg);
    }
    if(args.dump().size()>1024*1024)throw std::invalid_argument("Script arguments exceed one MiB");
}
}
