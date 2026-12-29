// Local CPU probe. GameUi owns layout and pointer routing. No swapchain or GPU.
#include "runtime/GameUi.hpp"
#include <RmlUi/Core.h>
#include <lua.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using Ui = azurerender::GameUi;
using Json = nlohmann::json;
using Rect = std::array<float, 4>;

struct Renderer final : Rml::RenderInterface {
    std::uintptr_t next = 0;
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>, Rml::Span<const int>) override { return ++next; }
    void RenderGeometry(Rml::CompiledGeometryHandle, Rml::Vector2f, Rml::TextureHandle) override {}
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override {}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String&) override { size = {16, 16}; return ++next; }
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>, Rml::Vector2i) override { return ++next; }
    void ReleaseTexture(Rml::TextureHandle) override {}
    void EnableScissorRegion(bool) override {}
    void SetScissorRegion(Rml::Rectanglei) override {}
};

void require(bool valid, const std::string& message) {
    if (!valid) throw std::runtime_error(message);
}

int bridge(lua_State* state) {
    auto& ui = *static_cast<Ui*>(lua_touserdata(state, lua_upvalueindex(1)));
    const std::string op = luaL_checkstring(state, 1);
    const char* name = luaL_checkstring(state, 2);
    try {
        if (op == "focus") ui.focus(name);
        else if (op == "visible") ui.setVisible(name, lua_toboolean(state, 3) != 0);
        else if (op == "class") ui.setClass(name, luaL_checkstring(state, 3), lua_toboolean(state, 4) != 0);
        else if (op == "text") ui.setText(name, luaL_checkstring(state, 3));
        else if (op == "value") {
            lua_pushstring(state, ui.formValue(name).c_str());
            return 1;
        }
        else if (op == "set") ui.setFormValue(name, luaL_checkstring(state, 3));
        else throw std::runtime_error("Unknown UI bridge call");
    } catch (const std::exception& e) {
        lua_pushstring(state, e.what());
        return lua_error(state);
    }
    return 0;
}

Rect bounds(Rml::Element& el) {
    const auto p = el.GetAbsoluteOffset(Rml::BoxArea::Border);
    const auto s = el.GetBox().GetSize(Rml::BoxArea::Border);
    return {p.x, p.y, s.x, s.y};
}

Rml::Element& part(Rml::Element& el, const std::string& tag) {
    for (int i = 0; i < el.GetNumChildren(true); ++i)
        if (el.GetChild(i)->GetTagName() == tag) return *el.GetChild(i);
    throw std::runtime_error("Missing native slider part " + tag);
}

int midpoint(float x, float width) { return static_cast<int>(std::lround(x + width * .5f)); }

void measure(const char* font, int width, int height, float density, Json& report) {
    Renderer renderer;
    Ui ui("preview.rml", std::filesystem::u8path(font), renderer);
    ui.resize(width, height, density);
    auto& context = *Rml::GetContext(0);
    auto& doc = *context.GetDocument(0);
    std::unique_ptr<lua_State, decltype(&lua_close)> vm(luaL_newstate(), lua_close);
    auto* lua = vm.get();
    require(lua != nullptr, "Lua initialization failed");
    luaL_openlibs(lua);
    lua_pushlightuserdata(lua, &ui);
    lua_pushcclosure(lua, bridge, 1);
    lua_setglobal(lua, "bridge");
    if (luaL_dofile(lua, "preview.lua")) throw std::runtime_error(lua_tostring(lua, -1));
    std::vector<std::string> actions;
    ui.setActionHandler([&](std::string action) { actions.push_back(action); });
    auto counter = [&](const char* name) {
        lua_getglobal(lua, name);
        const int value = static_cast<int>(lua_tointeger(lua, -1));
        lua_pop(lua, 1);
        return value;
    };
    auto tick = [&]() {
        const auto pending = std::move(actions);
        actions.clear();
        lua_getglobal(lua, "tick");
        for (const auto& action : pending) lua_pushstring(lua, action.c_str());
        if (lua_pcall(lua, static_cast<int>(pending.size()), 0, 0))
            throw std::runtime_error(lua_tostring(lua, -1));
        ui.update(1.0 / 60);
    };
    auto settle = [&]() { for (int i = 0; i < 18; ++i) tick(); };
    auto click = [&](const std::string& id, const std::string& expected) {
        const auto r = ui.bounds(id);
        const int x = midpoint(r[0], r[2]), y = midpoint(r[1], r[3]);
        require(ui.wantsPointer(x, y), "Inactive pointer target: " + id);
        ui.pointer(x, y, true);
        tick();
        ui.pointer(x, y, false);
        report["clicks"].push_back({{"id", id}, {"point", {x, y}}, {"events", actions}});
        require(actions == std::vector<std::string>{expected}, "Wrong click target: " + id);
        tick();
    };
    settle();
    click("display-toggle", "display-toggle");
    settle();
    click("settings-tab-graphics", "settings-tab-graphics");
    settle();

    const std::string range = "settings-scale-percent";
    auto* slider = doc.GetElementById(range);
    require(slider != nullptr, "Missing range");
    auto& bar = part(*slider, "sliderbar");
    auto& track = part(*slider, "slidertrack");
    report["track"] = bounds(track);
    report["bar"] = bounds(bar);
    report["panel"] = ui.bounds("display-panel");
    for (const auto* id : {"settings-tab-general", "settings-tab-graphics", "settings-close",
                           "settings-mode-windowed", "settings-mode-full", "display-resolution",
                           "settings-quality-label", "settings-quality-low", "settings-quality-medium",
                           "settings-quality-high", "settings-scale-label", "settings-scale-percent",
                           "settings-scale-value", "settings-vsync-on", "settings-vsync-off",
                           "display-frame-active", "display-frame-inactive", "settings-rate-30",
                           "settings-rate-60", "settings-rate-120", "settings-rate-144", "settings-rates-reset"}) {
        const auto r = ui.bounds(id);
        report["bounds"][id] = r;
        auto* control = doc.GetElementById(id);
        require(control && control->IsVisible(true), std::string("Hidden: ") + id);
        const std::string name = id;
        if (name.find("settings-quality-") == 0 || name.find("settings-scale-") == 0) {
            require(control->GetScrollWidth() <= control->GetClientWidth() + 1.f,
                    "Horizontal clipping: " + name);
            require(control->GetScrollHeight() <= control->GetClientHeight() + 1.f,
                    "Vertical clipping: " + name);
        }
        auto* hit = context.GetElementAtPoint({r[0] + .5f * r[2], r[1] + .5f * r[3]});
        while (hit && hit->GetId() != id) hit = hit->GetParentNode();
        report["hits"][id] = hit != nullptr;
    }
    for (const std::string id : {"settings-quality-low", "settings-quality-medium", "settings-quality-high"}) {
        click(id, id);
        require(doc.GetElementById(id)->IsClassSet("selected"), "Selection not reflected: " + id);
    }
    require(bar.IsVisible(true) && track.IsVisible(true), "Slider not visible");
    for (const int target : {35, 50, 75, 100}) {
        const int before = counter("writes"), old = counter("committed");
        const auto b = bounds(bar), t = bounds(track);
        const int x = midpoint(b[0], b[2]), y = midpoint(b[1], b[3]);
        const float position = static_cast<float>(target - 35) / 65.f;
        const int to = midpoint(t[0] + position * (t[2] - b[2]), b[2]);
        require(context.GetElementAtPoint({float(x), float(y)}) == &bar, "Slider thumb misses pointer");
        ui.pointer(x, y, true);
        tick();
        auto steps = Json::array();
        for (int step = 1; step <= 10; ++step) {
            ui.pointer(x + (to - x) * step / 10, y, true);
            tick();
            const float value = std::stof(ui.formValue(range));
            steps.push_back(value);
            require(ui.text("settings-scale-value") == std::to_string(static_cast<int>(value)) + "%",
                    "Preview label lagged the thumb");
            require(counter("writes") == before && counter("committed") == old, "Premature commit");
        }
        ui.pointer(to, y, false);
        const auto events = actions;
        tick();
        report["drags"].push_back({{"from", x}, {"to", to}, {"y", y}, {"target", target}, {"steps", steps},
                                   {"events", events}, {"writes", counter("writes") - before},
                                   {"value", std::stof(ui.formValue(range))}, {"label", ui.text("settings-scale-value")}});
        require(counter("committed") == target, "Release did not commit");
    }
    report["memoryWrites"] = counter("writes");
    auto key = [&](int code) {
        require(ui.wantsNavigationKey(code), "Unexpected keyboard routing");
        ui.key(code, true);
        report["keys"].push_back({{"key", code}, {"events", actions}});
        tick();
        ui.key(code, false);
        tick();
        report["keys"].back()["preview"] = ui.text("settings-scale-value");
        report["keys"].back()["committed"] = counter("committed");
    };
    auto focusSlider = [&]() {
        ui.focus(range);
        report["focusEvents"].push_back(actions);
        tick();
    };
    focusSlider();
    key(263);
    key(263);
    require(counter("committed") == 100 && ui.text("settings-scale-value") == "98%", "Keyboard preview");
    key(257);
    key(257);
    require(counter("committed") == 98 && counter("writes") == 8, "Keyboard commit or same value");
    lua_pushboolean(lua, 1);
    lua_setglobal(lua, "reject");
    key(263);
    key(257);
    require(counter("committed") == 98 && ui.text("settings-scale-value") == "98%" &&
            std::stof(ui.formValue(range)) == 98 && counter("writes") == 8, "Failed save recovery");
    lua_pushboolean(lua, 0);
    lua_setglobal(lua, "reject");
    key(263);
    click("settings-tab-general", "settings-tab-general");
    require(counter("committed") == 97 && counter("writes") == 9, "Tab switch commit");
    click("settings-tab-graphics", "settings-tab-graphics");
    settle();
    focusSlider();
    key(263);
    click("settings-close", "display-toggle");
    settle();
    require(!doc.GetElementById("display-panel")->IsVisible(), "Panel did not close");
    require(counter("committed") == 96, "Close commit");
    report["totalWrites"] = counter("writes");

    // A release off the control may not produce a click. Record exactly
    // what GameUi delivered and require the subsequent blur to settle it.
    click("display-toggle", "display-toggle");
    settle();
    const auto thumb = bounds(bar);
    const int x = midpoint(thumb[0], thumb[2]), y = midpoint(thumb[1], thumb[3]);
    const int outside = static_cast<int>(bounds(track)[0]) - 30;
    ui.pointer(x, y, true);
    tick();
    for (int i = 1; i <= 10; ++i) {
        ui.pointer(x + (outside - x) * i / 10, y, true);
        tick();
        require(counter("writes") == 10 && counter("committed") == 96, "Early outside commit");
    }
    ui.pointer(outside, y, false);
    report["outside"]["releaseEvents"] = actions;
    settle();
    report["outside"]["onRelease"] = counter("committed");
    report["outside"]["preview"] = ui.text("settings-scale-value");
    require(ui.text("settings-scale-value") == "35%", "Outside preview mismatch");
    ui.focus("settings-close");
    report["outside"]["blurEvents"] = actions;
    tick();
    report["outside"]["afterBlur"] = counter("committed");
    require(counter("committed") == 35 && counter("writes") == 11, "Outside commit count");
    click("settings-close", "display-toggle");
    settle();
    require(counter("writes") == 11, "Redundant close commit");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 5) return 2;
    Json report;
    try {
        measure(argv[1], std::stoi(argv[2]), std::stoi(argv[3]), std::stof(argv[4]), report);
    } catch (const std::exception& error) {
        report["error"] = error.what();
    }
    std::cout << report.dump() << '\n';
    return report.contains("error") ? 1 : 0;
}
