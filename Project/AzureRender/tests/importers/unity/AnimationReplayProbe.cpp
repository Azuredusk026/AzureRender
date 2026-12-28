// CPU-only test host for a trusted replay and a published typed animation graph.
// The first input line is the graph. The remaining input is the repository test.
#include "runtime/AnimationStateMachine.hpp"

#include <lua.hpp>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using Json = nlohmann::json;
using Machine = azurerender::AnimationStateMachine;

void push(lua_State* L, const Json& field) {
    if (field.is_string()) {
        const auto& text = field.get_ref<const std::string&>();
        lua_pushlstring(L, text.data(), text.size());
    } else if (field.is_boolean()) lua_pushboolean(L, field.get<bool>());
    else if (field.is_number_integer()) lua_pushinteger(L, field.get<lua_Integer>());
    else if (field.is_number()) lua_pushnumber(L, field.get<double>());
    else throw std::invalid_argument("Expected scalar event payload");
}

Json inputs(lua_State* L) {
    if (!lua_istable(L, 1)) throw std::invalid_argument("Missing input pairs");
    const lua_Unsigned count = lua_rawlen(L, 1);
    if (count == 0 || count > 128) throw std::invalid_argument("Invalid input count");
    auto result = Json::object();
    for (lua_Unsigned i = 1; i <= count; ++i) {
        lua_rawgeti(L, 1, static_cast<lua_Integer>(i));
        if (!lua_istable(L, -1) || lua_rawlen(L, -1) != 2)
            throw std::invalid_argument("Expected a parameter pair");
        lua_rawgeti(L, -1, 1);
        if (lua_type(L, -1) != LUA_TSTRING) throw std::invalid_argument("Missing parameter name");
        const std::string key = lua_tostring(L, -1);
        if (key.empty() || key.size() > 64 || result.contains(key))
            throw std::invalid_argument("Duplicate or invalid parameter");
        lua_rawgeti(L, -2, 2);
        if (lua_isboolean(L, -1)) result[key] = lua_toboolean(L, -1) != 0;
        else if (lua_isinteger(L, -1)) result[key] = lua_tointeger(L, -1);
        else if (lua_type(L, -1) == LUA_TNUMBER) result[key] = lua_tonumber(L, -1);
        else throw std::invalid_argument("Unsupported parameter value");
        lua_pop(L, 3);
    }
    return result;
}

struct Probe {
    Machine initial;
    Machine machine;

    explicit Probe(const Json& data) : initial(Machine::parse(data)), machine(initial) {}
    int patch(lua_State* L) {
        machine.setParameters(inputs(L));
        return 0;
    }
    int reset(lua_State*) {
        machine = initial;
        return 0;
    }
    int advance(lua_State* L) {
        const auto dt = luaL_checknumber(L, 1);
        if (!(dt > 0 && dt <= 1)) throw std::invalid_argument("Invalid replay time step");
        machine.advance(dt);
        return sample(L);
    }
    int play(lua_State* L) {
        if (lua_type(L, 2) != LUA_TSTRING) throw std::invalid_argument("Missing start state");
        machine.playFromStart(lua_tostring(L, 2), inputs(L));
        return sample(L);
    }
    int select(lua_State* L) {
        if (lua_type(L, 1) != LUA_TSTRING) throw std::invalid_argument("Missing animation state");
        machine.select(lua_tostring(L, 1));
        return sample(L);
    }
    int sample(lua_State* L) {
        lua_pushstring(L, machine.state().c_str());
        lua_pushinteger(L, machine.clip());
        lua_pushnumber(L, machine.time());
        return 3;
    }
    int surfaces(lua_State* L) {
        const std::string parameter = luaL_checkstring(L, 1);
        for (const auto& frame : machine.clipLayers()) {
            if (!frame.layer) continue;
            const auto& sets = frame.layer->visibilitySets;
            for (std::size_t i = 0; i < sets.size(); ++i) {
                const auto& set = sets[i];
                if (parameter != set.parameter) continue;
                const auto position = frame.selections.at(i);
                if (position >= set.choiceCount || position >= 32)
                    throw std::out_of_range("Invalid visibility index");
                lua_pushinteger(L, position);
                lua_newtable(L);
                lua_Integer size = 0;
                for (const auto& [node, mask] : set.members) {
                    if ((mask & (std::uint32_t{1} << position)) == 0) continue;
                    lua_pushinteger(L, node);
                    lua_rawseti(L, -2, ++size);
                }
                return 2;
            }
        }
        throw std::invalid_argument("Missing visibility input: " + parameter);
    }
    int events(lua_State* L) {
        const auto events = machine.takeEvents();
        lua_createtable(L, static_cast<int>(events.size()), 0);
        lua_Integer n = 0;
        for (const auto& row : events) {
            lua_createtable(L, static_cast<int>(row.size()), 0);
            lua_Integer i = 0;
            for (const auto& field : row) {
                push(L, field);
                lua_rawseti(L, -2, ++i);
            }
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }
};

template<int (Probe::*callback)(lua_State*)>
void bind(lua_State* L, Probe& probe, const char* name) {
    lua_pushlightuserdata(L, &probe);
    lua_pushcclosure(L, [](lua_State* vm) {
        auto* instance = static_cast<Probe*>(lua_touserdata(vm, lua_upvalueindex(1)));
        try {
            return (instance->*callback)(vm);
        } catch (const std::exception& error) {
            lua_pushstring(vm, error.what());
        }
        return lua_error(vm);
    }, 1);
    lua_setfield(L, -2, name);
}
} // namespace

int main() {
    try {
        std::string document;
        if (!std::getline(std::cin, document)) throw std::invalid_argument("Missing animation graph");
        Probe instance(Json::parse(document));
        const std::string code(std::istreambuf_iterator<char>(std::cin), {});
        std::unique_ptr<lua_State, decltype(&lua_close)> state(luaL_newstate(), lua_close);
        if (!state) throw std::bad_alloc();
        lua_State* L = state.get();
        luaL_requiref(L, "_G", luaopen_base, 1);
        luaL_requiref(L, "table", luaopen_table, 1);
        luaL_requiref(L, "string", luaopen_string, 1);
        luaL_requiref(L, "math", luaopen_math, 1);
        luaL_requiref(L, "utf8", luaopen_utf8, 1);
        lua_settop(L, 0);
        lua_newtable(L);
        bind<&Probe::patch>(L, instance, "patch");
        bind<&Probe::play>(L, instance, "play");
        bind<&Probe::sample>(L, instance, "sample");
        bind<&Probe::select>(L, instance, "select");
        bind<&Probe::reset>(L, instance, "reset");
        bind<&Probe::advance>(L, instance, "advance");
        bind<&Probe::events>(L, instance, "events");
        bind<&Probe::surfaces>(L, instance, "surfaces");
        lua_setglobal(L, "machine");
        if (luaL_loadbufferx(L, code.data(), code.size(), "replay", "t") || lua_pcall(L, 0, 1, 0)) {
            const char* detail = lua_tostring(L, -1);
            throw std::runtime_error(detail ? detail : "Lua replay failed");
        }
        if (lua_type(L, -1) != LUA_TSTRING) throw std::runtime_error("Missing replay observations");
        std::cout << Json::parse(lua_tostring(L, -1)).dump() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
