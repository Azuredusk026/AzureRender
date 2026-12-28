#pragma once

#include "runtime/IScriptWatch.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <string_view>
extern "C" {
#include <lua.h>
}

namespace azurerender::lua_watch {

// Take a bounded snapshot of script-published fields. The only traversed
// objects are plain table entries. Never index a proxy, stringify a Lua
// object, invoke a callback or enumerate a script's private environment.
class Reader {
public:
    explicit Reader(ScriptWatchFrame& target) : result_(target) {}

    template<class Environment>
    bool inspect(lua_State* state, const Environment& environment,
                 const std::string& node, const std::string& asset) {
        if (scripts_++ == 64 || !lua_checkstack(state, 10)) {
            result_.truncated = true;
            return false;
        }
        const StackScope stack{state, lua_gettop(state)};
        environment.push();
        lua_pushliteral(state, "editor_watch");
        lua_rawget(state, -2);
        if (lua_istable(state, -1)) readTable(state, node, asset, {});
        else if (!lua_isnil(state, -1)) ++result_.skipped;
        return !result_.truncated;
    }

private:
    struct StackScope {
        lua_State* state;
        int top;
        ~StackScope() { lua_settop(state, top); }
    };
    ScriptWatchFrame& result_;
    std::size_t scripts_ = 0;
    std::size_t visits_ = 0;

    static std::optional<std::string> text(lua_State* state, int index, std::size_t limit) {
        if (lua_type(state, index) != LUA_TSTRING) return {};
        std::size_t size = 0;
        const auto* bytes = lua_tolstring(state, index, &size);
        if (size > limit) return {};
        const std::string_view value(bytes, size);
        if (std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; }))
            return {};
        // Lua strings can contain arbitrary bytes. Apply the same strict
        // UTF-8 check as the command transport before displaying any text.
        if (std::any_of(value.begin(), value.end(), [](unsigned char c) { return c >= 128; })) {
            try { static_cast<void>(nlohmann::json(value).dump()); }
            catch (const nlohmann::json::type_error&) { return {}; }
        }
        return std::string(value);
    }

    static std::optional<ScriptWatchValue> scalar(lua_State* state) {
        switch (lua_type(state, -1)) {
        case LUA_TBOOLEAN: return lua_toboolean(state, -1) != 0;
        case LUA_TNUMBER:
            if (lua_isinteger(state, -1)) return static_cast<std::int64_t>(lua_tointeger(state, -1));
            if (const double value = lua_tonumber(state, -1); std::isfinite(value)) return value;
            break;
        case LUA_TSTRING:
            if (auto value = text(state, -1, 256)) return std::move(*value);
            break;
        }
        return {};
    }

    void readTable(lua_State* state, const std::string& node, const std::string& asset,
                   const std::string& group) {
        const int table = lua_gettop(state);
        lua_pushnil(state);
        while (lua_next(state, table)) {
            if (++visits_ > 512 || result_.fields.size() == 256) {
                result_.truncated = true;
                return; // The enclosing environment scope unwinds both traversals.
            }
            const auto name = text(state, -2, 64);
            if (!name || name->empty()) ++result_.skipped;
            else if (group.empty() && lua_istable(state, -1)) {
                readTable(state, node, asset, *name);
                if (result_.truncated) return;
            } else if (auto value = scalar(state)) {
                result_.fields.emplace(ScriptWatchKey{node, asset, group, *name}, std::move(*value));
            } else ++result_.skipped;
            lua_pop(state, 1);
        }
    }
};

} // namespace azurerender::lua_watch
