// Windows-only integration test. All save paths are derived from a fresh,
// tagged child of build/runs. No default project or save directory is used.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "runtime/ProjectSaveStore.hpp"
#include "foundation/NativeFilePath.hpp"
#include <lua.hpp>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Store = azurerender::ProjectSaveStore;
constexpr auto slot = "room-graphics-options";

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Session {
    Store store;
    Json writes = Json::array();
    int attempts = 0;
    int errorCode = 0;
    Session(const fs::path& path, const std::string& id) : store(path, id) {}
};

// Only the graphics payload (three integers) crosses this test adapter.
int saveCall(lua_State* vm) {
    auto& test = *static_cast<Session*>(lua_touserdata(vm, lua_upvalueindex(1)));
    try {
        const std::string name = luaL_checkstring(vm, 1);
        if (lua_gettop(vm) == 1) {
            const auto data = test.store.read(name);
            if (data.is_null()) {
                lua_pushnil(vm);
            } else {
                require(name == slot && data.is_array() && data.size() == 3, "Unexpected payload");
                lua_createtable(vm, 3, 0);
                for (int i = 0; i < 3; ++i) {
                    lua_pushinteger(vm, data.at(i).get<int>());
                    lua_rawseti(vm, -2, i + 1);
                }
            }
            return 1;
        }
        require(name == slot && lua_istable(vm, 2) && lua_rawlen(vm, 2) == 3, "Unexpected write");
        Json data = Json::array();
        for (int i = 1; i <= 3; ++i) {
            lua_rawgeti(vm, 2, i);
            require(lua_isinteger(vm, -1), "Expected integer settings");
            data.push_back(lua_tointeger(vm, -1));
            lua_pop(vm, 1);
        }
        ++test.attempts;
        try {
            test.store.write(name, data);
        } catch (const std::system_error& error) {
            test.errorCode = error.code().value();
            lua_pushboolean(vm, 0);
            return 1;
        }
        require(test.store.read(name) == data, "Store did not return the committed value");
        test.writes.push_back(data);
        lua_pushboolean(vm, 1);
        return 1;
    } catch (const std::exception& error) {
        lua_pushstring(vm, error.what());
    }
    return lua_error(vm);
}

void run(const std::string& mode) {
    const auto cwd = fs::current_path();
    const auto runs = fs::path(__FILE__).parent_path().parent_path().parent_path() / "build/runs";
    const auto root = cwd / "test-profile";
    const auto leaf = cwd.filename().string();
    require(runs.is_absolute() && cwd.parent_path().parent_path() == runs &&
            fs::is_regular_file(cwd.parent_path() / "budget.json") &&
            leaf.size() == 38 && leaf.substr(0, 6) == "store-" &&
            leaf.find_first_not_of("0123456789abcdef", 6) == std::string::npos &&
            fs::is_directory(root) && fs::canonical(root) == root, "Invalid isolated test root");
    const std::string id = "c44-" + leaf.substr(6);
    Session test(root, id);
    const auto directory = test.store.contentDirectory("probe").parent_path();
    const auto target = directory / "save-room-graphics-options.json";
    require(directory.parent_path() == azurerender::nativeFilePath(root) &&
            azurerender::nativeFilePath(fs::weakly_canonical(directory)) == directory, "Redirected test slot");
    if (mode == "create") {
        require(fs::is_empty(root), "Test root in use");
    } else {
        require(fs::is_regular_file(target) && azurerender::nativeFilePath(fs::canonical(target)) == target && fs::hard_link_count(target) == 1,
                "Missing or redirected test snapshot");
    }
    const auto before = test.store.read(slot);
    std::unique_ptr<void, decltype(&CloseHandle)> handle(nullptr, CloseHandle);
    if (mode == "reject") {
        const auto file = CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
        require(file != INVALID_HANDLE_VALUE, "Cannot reserve the test snapshot");
        handle.reset(file);
    }
    std::unique_ptr<lua_State, decltype(&lua_close)> vm(luaL_newstate(), lua_close);
    require(vm != nullptr, "Cannot start Lua");
    auto* lua = vm.get();
    luaL_openlibs(lua);
    lua_pushlightuserdata(lua, &test);
    lua_pushcclosure(lua, saveCall, 1);
    lua_setglobal(lua, "storeCall");
    lua_pushstring(lua, mode.c_str());
    lua_setglobal(lua, "phase");
    if (luaL_dofile(lua, "exercise.lua")) throw std::runtime_error(lua_tostring(lua, -1));
    handle.reset();
    const auto after = test.store.read(slot);
    if (mode == "reject") {
        require(test.attempts == 1 && test.writes.empty() && test.errorCode == ERROR_SHARING_VIOLATION &&
                before == after, "Sharing violation did not preserve the prior value");
    } else {
        require(test.errorCode == 0 && test.attempts == static_cast<int>(test.writes.size()), "Unexpected failure");
    }
    std::cout << Json{{"pid", GetCurrentProcessId()}, {"project", id}, {"mode", mode},
                      {"before", before}, {"after", after}, {"attempts", test.attempts},
                      {"writes", test.writes}, {"win32Error", test.errorCode}}.dump() << '\n';
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        run(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
