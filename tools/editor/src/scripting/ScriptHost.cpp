#include "ScriptHost.h"

#include "../asset/AnimatorController.h"
#include "../asset/AssetDatabase.h"
#include "../audio/Audio.h"
#include "../scene/AnimatorComponent.h"
#include "../scene/BoxColliderComponent.h"
#include "../scene/CircleColliderComponent.h"
#include "../scene/Component.h"
#include "../scene/CameraComponent.h"
#include "../scene/LuaComponent.h"
#include "../scene/ParticleSystemComponent.h"
#include "../scene/Rigidbody2DComponent.h"
#include "../scene/Entity.h"
#include "../scene/Scene.h"
#include "../scene/ScriptComponent.h"
#include "../scene/SpriteRendererComponent.h"
#include "../scene/TextComponent.h"
#include "../scene/TilemapComponent.h"
#include "../scene/TransformComponent.h"
#include "../asset/Pak.h"
#include "../asset/Tileset.h"
#include "../asset/TextureImportSettings.h"

#include <NaraGame/assets/MiniJson.h>
#include <NaraGame/core/Application.h>
#include <NaraGame/input/Input.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <queue>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(NARAGAME_SCENE_EDITOR_HAS_LUA) && NARAGAME_SCENE_EDITOR_HAS_LUA
extern "C" {
#include <lua.h>
#include <lualib.h>
#include <lauxlib.h>
}
#endif

namespace SceneEditor {

void ScriptHost::AppendLine(const std::string& line) {
    m_outputLog.push_back(line);
    if (m_outputLog.size() > kOutputLogMax) {
        m_outputLog.erase(
            m_outputLog.begin(),
            m_outputLog.begin() +
                (m_outputLog.size() - kOutputLogMax));
    }
}

#if defined(NARAGAME_SCENE_EDITOR_HAS_LUA) && NARAGAME_SCENE_EDITOR_HAS_LUA
// -----------------------------------------------------------------
// Lua-backed implementation. The interpreter ships with a built-in
// default `OnAnimationEvent` handler so the editor reads the same
// "function call" lines whether or not the user has authored a
// custom script yet.
// -----------------------------------------------------------------

// Resolve the host pointer stashed as the closure upvalue. Used by
// every animator API callback to find its way back to the C++
// world.
static ScriptHost* HostFromUpvalue(lua_State* L) {
    return static_cast<ScriptHost*>(
        lua_touserdata(L, lua_upvalueindex(1)));
}

// Walks the bound scene + returns the AnimatorComponent attached
// to the named entity, or nullptr when either the entity or the
// component is missing. Scripts that drive a missing entity just
// silently no-op.
static AnimatorComponent* FindAnimator(ScriptHost* host,
                                       const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<AnimatorComponent>();
}

// Same pattern for TransformComponent. Every entity carries one
// by convention, so a missing return value here usually means a
// stale entity name in the script.
static TransformComponent* FindTransform(ScriptHost* host,
                                         const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<TransformComponent>();
}

static Rigidbody2DComponent* FindRigidbody(ScriptHost* host,
                                           const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<Rigidbody2DComponent>();
}

// Map an editor-friendly key name to ImGui's enum. Supports the
// canonical 1-character A-Z / 0-9 spellings plus the most-used
// named keys (arrows, modifiers, common control keys). Anything
// the table doesn't know about returns ImGuiKey_None which the
// callbacks then treat as "key isn't down" -- no scripting error.
static NaraGame::Key LookupInputKey(const char* name) {
    using NaraGame::Key;
    if (!name || !name[0]) return Key::Unknown;
    if (name[1] == '\0') {
        char c = name[0];
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
        if (c >= 'A' && c <= 'Z') return Key(int(Key::A) + (c - 'A'));
        if (c >= '0' && c <= '9') return Key(int(Key::Num0) + (c - '0'));
    }
    struct Entry { const char* name; Key key; };
    static const Entry kTable[] = {
        {"Space",Key::Space},{"Enter",Key::Enter},{"Return",Key::Enter},
        {"Escape",Key::Escape},{"Esc",Key::Escape},{"Tab",Key::Tab},
        {"Backspace",Key::Backspace},{"Home",Key::Home},{"End",Key::End},
        {"PageUp",Key::PageUp},{"PageDown",Key::PageDown},
        {"Up",Key::Up},{"UpArrow",Key::Up},{"Down",Key::Down},
        {"DownArrow",Key::Down},{"Left",Key::Left},{"LeftArrow",Key::Left},
        {"Right",Key::Right},{"RightArrow",Key::Right},
        {"LeftShift",Key::LeftShift},{"RightShift",Key::LeftShift},
        {"LeftCtrl",Key::LeftCtrl},{"RightCtrl",Key::LeftCtrl},
        {"LeftAlt",Key::LeftAlt},{"RightAlt",Key::LeftAlt},
    };
    for (const Entry& e : kTable) {
        if (std::strcmp(e.name, name) == 0) return e.key;
    }
    return Key::Unknown;
}

// input.is_key_down / is_key_pressed / is_key_released /
// mouse_position / is_mouse_down / is_mouse_pressed /
// is_mouse_released / mouse_wheel. Routes through ImGui's already-
// polled input state, so scripts see exactly what the editor's
// own panels see this frame -- no separate polling layer to keep
// in sync.
// M9c18 action -> key bindings. Lives in a per-process map
// rather than the ScriptHost upvalue chain because the input
// table is registered with zero closure upvalues (its handlers
// pull straight from ImGui's thread-local context). The
// bindings survive a scene swap; they reset only on Unbind,
// SetEmpty, or Lua state teardown. Persistence is up to the
// caller -- a typical settings UI walks these into the
// savegame state table + reloads on boot.
// Multi-key: each action stores a list of keys so a script can
// register several inputs for the same action (e.g. arrow keys +
// WASD). Any key in the list being down/pressed satisfies the
// action query.
static std::unordered_map<std::string, std::vector<std::string>>&
ActionBindings() {
    static std::unordered_map<std::string, std::vector<std::string>> map;
    return map;
}

// M10c1 read-side helper so ScriptHost members (which live in
// the surrounding namespace) can reach the per-process binding
// table without re-declaring it. The function-local static
// pattern is the same as ActionBindings() right above.
const std::unordered_map<std::string, std::vector<std::string>>&
ActionBindingsConst() {
    return ActionBindings();
}

// Forward declarations -- LuaToJson + JsonToLua live further down
// in this file (next to the savegame implementations) but the
// component.* bindings need them up here.
static NaraGame::MiniJson::Value LuaToJson(
        lua_State* L, int idx,
        std::unordered_set<const void*>& visited);
static void JsonToLua(lua_State* L,
                       const NaraGame::MiniJson::Value& v);

// M11c3 custom-component default-fields table. Lua's
// component.register(name, defaults) writes the defaults here +
// the ComponentRegistry fallback installed at ScriptHost init
// reads them back to seed a fresh LuaComponent. Persistent across
// scene swaps; cleared only at ScriptHost teardown.
static std::unordered_map<std::string, NaraGame::MiniJson::Value>&
CustomComponentDefaults() {
    static std::unordered_map<std::string, NaraGame::MiniJson::Value> map;
    return map;
}

// component.register(name, defaults) -> nil. Registers a custom
// component type. `defaults` is a Lua table whose keys become the
// component's field names; values are copied as the initial JSON
// payload when scene.add_component(entity, name) fires. Re-
// registering a name overwrites the defaults (useful during
// hot-reload). Empty table = component with no fields.
static int LuaComponentRegister(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    if (!name || !*name) return 0;
    if (lua_gettop(L) < 2 || lua_isnil(L, 2)) {
        CustomComponentDefaults()[name] = NaraGame::MiniJson::Value::MakeObject();
        return 0;
    }
    luaL_checktype(L, 2, LUA_TTABLE);
    std::unordered_set<const void*> visited;
    NaraGame::MiniJson::Value def = LuaToJson(L, 2, visited);
    if (!def.IsObject()) def = NaraGame::MiniJson::Value::MakeObject();
    CustomComponentDefaults()[name] = std::move(def);
    return 0;
}

// component.get(entity, type) -> table or nil. Returns a copy of
// the LuaComponent's fields as a fresh Lua table. Mutating the
// returned table does NOT write back -- pair with component.set.
static int LuaComponentGet(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) { lua_pushnil(L); return 1; }
    const char* entityName = luaL_checkstring(L, 1);
    const char* typeName   = luaL_checkstring(L, 2);
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) { lua_pushnil(L); return 1; }
    for (const auto& c : e->components) {
        if (!c || std::strcmp(c->TypeName(), typeName) != 0) continue;
        if (auto* lc = dynamic_cast<LuaComponent*>(c.get())) {
            JsonToLua(L, lc->Fields());
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

// component.set(entity, type, table) -> bool. Replaces the
// LuaComponent's field table with the supplied one. Returns true
// when the component existed + was updated, false otherwise.
static int LuaComponentSet(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) { lua_pushboolean(L, 0); return 1; }
    const char* entityName = luaL_checkstring(L, 1);
    const char* typeName   = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TTABLE);
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) { lua_pushboolean(L, 0); return 1; }
    for (const auto& c : e->components) {
        if (!c || std::strcmp(c->TypeName(), typeName) != 0) continue;
        if (auto* lc = dynamic_cast<LuaComponent*>(c.get())) {
            std::unordered_set<const void*> visited;
            NaraGame::MiniJson::Value v = LuaToJson(L, 3, visited);
            if (!v.IsObject()) v = NaraGame::MiniJson::Value::MakeObject();
            lc->Fields() = std::move(v);
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

// component.types() -> table. Returns the sorted list of names
// currently registered via component.register. Useful for an
// in-game "add a custom component" picker UI written in Lua.
static int LuaComponentTypes(lua_State* L) {
    std::vector<std::string> names;
    names.reserve(CustomComponentDefaults().size());
    for (const auto& kv : CustomComponentDefaults()) {
        names.push_back(kv.first);
    }
    std::sort(names.begin(), names.end());
    lua_createtable(L, int(names.size()), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        lua_pushlstring(L, names[i].data(), names[i].size());
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

// M10c5 dialog.* table. A polling-based dialog box surface
// rendered by EditorApp::DrawDialogPanel in both editor and
// standalone modes. Lua's typical pattern:
//
//   dialog.show("You found a key!")
//   -- single-button OK; closes when the player clicks it
//
//   dialog.choices("Save and quit?", {"Save", "Discard", "Cancel"})
//   -- multi-button modal; sets last_choice to the picked index
//      (1-based) when the player clicks
//
//   -- Lua then polls each frame in OnUpdate:
//   if not dialog.is_visible() then
//     local pick = dialog.last_choice()
//     if pick == 1 then ... end
//   end
//
// The state lives on the host (one dialog at a time; a second
// show() before the first is dismissed replaces it).
static int LuaDialogShow(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host) return 0;
    const char* text = luaL_checkstring(L, 1);
    std::vector<std::string> choices;
    // The OK fallback button is implicit when no choices are
    // passed -- DrawDialogPanel renders an "OK" button (index 0)
    // so a plain dialog.show("hi") still dismisses cleanly.
    host->ShowDialog(text ? std::string(text) : std::string{},
                      std::move(choices));
    return 0;
}
static int LuaDialogChoices(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host) return 0;
    const char* text = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    std::vector<std::string> choices;
    const lua_Integer n = luaL_len(L, 2);
    choices.reserve(size_t(n > 0 ? n : 0));
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_geti(L, 2, i);
        if (lua_isstring(L, -1)) {
            choices.emplace_back(lua_tostring(L, -1));
        } else {
            choices.emplace_back();  // keep indexing aligned
        }
        lua_pop(L, 1);
    }
    host->ShowDialog(text ? std::string(text) : std::string{},
                      std::move(choices));
    return 0;
}
static int LuaDialogHide(lua_State* L) {
    if (ScriptHost* host = HostFromUpvalue(L)) host->HideDialog();
    return 0;
}
static int LuaDialogIsVisible(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_pushboolean(L, host && host->IsDialogVisible());
    return 1;
}
// dialog.last_choice() -> int. Returns the 1-based index of the
// most recently picked option, or 0 if the dialog hasn't been
// dismissed via a choice click yet (or it was hidden via
// dialog.hide()). Using 0 + 1-based keeps the Lua side in sync
// with table indexing (choices[i]).
static int LuaDialogLastChoice(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host) { lua_pushinteger(L, 0); return 1; }
    const int v = host->LastDialogChoice();
    lua_pushinteger(L, v < 0 ? 0 : v + 1);
    return 1;
}

// M10c1 settings.* table. A pure visibility flag that flips
// ScriptHost::m_settingsVisible; EditorApp polls IsSettingsVisible()
// each frame + renders the overlay (audio sliders + key rebind) on
// top of the editor / standalone viewport. The settings UI itself
// lives entirely on the C++ side so a script doesn't need to draw
// ImGui itself to expose a settings menu -- it just calls
// `settings.show()` (typically on an ESC key handler) + the bound
// audio + action tables show up.
static int LuaSettingsShow(lua_State* L) {
    if (ScriptHost* host = HostFromUpvalue(L)) host->SetSettingsVisible(true);
    return 0;
}
static int LuaSettingsHide(lua_State* L) {
    if (ScriptHost* host = HostFromUpvalue(L)) host->SetSettingsVisible(false);
    return 0;
}
static int LuaSettingsToggle(lua_State* L) {
    if (ScriptHost* host = HostFromUpvalue(L)) host->ToggleSettingsVisible();
    return 0;
}
static int LuaSettingsIsVisible(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_pushboolean(L, host && host->IsSettingsVisible());
    return 1;
}

// input.bind(action, key_or_keys) -> nil. Stores the action -> key
// mapping; replaces any previous binding for `action`. The second
// argument accepts either a single key name (string) or an array of
// key names (table) so a script can bind e.g. both arrow keys and
// WASD to the same action.
static int LuaInputBind(lua_State* L) {
    const char* act = luaL_checkstring(L, 1);
    if (!act || !*act) return 0;
    std::vector<std::string> keys;
    if (lua_istable(L, 2)) {
        const int n = int(lua_rawlen(L, 2));
        keys.reserve(size_t(n));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            if (lua_isstring(L, -1)) {
                const char* k = lua_tostring(L, -1);
                if (k && *k) keys.emplace_back(k);
            }
            lua_pop(L, 1);
        }
    } else {
        const char* key = luaL_checkstring(L, 2);
        if (key && *key) keys.emplace_back(key);
    }
    if (!keys.empty()) ActionBindings()[act] = std::move(keys);
    return 0;
}

// input.unbind(action) -> bool. Removes the mapping. Returns
// true when the action existed; false when nothing changed.
static int LuaInputUnbind(lua_State* L) {
    const char* act = luaL_checkstring(L, 1);
    if (!act || !*act) { lua_pushboolean(L, 0); return 1; }
    lua_pushboolean(L,
        ActionBindings().erase(act) ? 1 : 0);
    return 1;
}

// input.binding(action) -> str. Reverse lookup so the settings
// UI can render "Jump = Space". For multi-key bindings the keys
// come back joined by ", " (e.g. "a, Left") which is what the
// rebind widget already prints. Returns "" when the action isn't
// bound.
static int LuaInputBinding(lua_State* L) {
    const char* act = luaL_checkstring(L, 1);
    auto& map = ActionBindings();
    auto it = map.find(act ? act : "");
    if (it == map.end()) { lua_pushstring(L, ""); return 1; }
    std::string joined;
    for (size_t i = 0; i < it->second.size(); ++i) {
        if (i) joined += ", ";
        joined += it->second[i];
    }
    lua_pushstring(L, joined.c_str());
    return 1;
}

// Run `check` against every key bound to the action + return true
// if any of them satisfies it. ImGuiKey_None keys are skipped (they
// mean "the key name didn't resolve") so a typo in one entry
// doesn't wipe out the whole action.
template <typename F>
static bool AnyKey(lua_State* L, int argIdx, F check) {
    const char* act = luaL_checkstring(L, argIdx);
    auto& map = ActionBindings();
    auto it = map.find(act ? act : "");
    if (it == map.end()) return false;
    for (const std::string& name : it->second) {
        NaraGame::Key k = LookupInputKey(name.c_str());
        if (k != NaraGame::Key::Unknown && check(k)) return true;
    }
    return false;
}

static int LuaInputIsActionDown(lua_State* L) {
    lua_pushboolean(L, AnyKey(L, 1,
        [](NaraGame::Key k) { return NaraGame::Input::IsKeyDown(k); }));
    return 1;
}
static int LuaInputIsActionPressed(lua_State* L) {
    (void)lua_gettop(L); // Engine input exposes physical press edges, not repeat.
    lua_pushboolean(L, AnyKey(L, 1,
        [](NaraGame::Key k) { return NaraGame::Input::IsKeyPressed(k); }));
    return 1;
}
static int LuaInputIsActionReleased(lua_State* L) {
    lua_pushboolean(L, AnyKey(L, 1,
        [](NaraGame::Key k) { return NaraGame::Input::IsKeyReleased(k); }));
    return 1;
}

static int LuaInputIsKeyDown(lua_State* L) {
    NaraGame::Key k = LookupInputKey(luaL_checkstring(L, 1));
    lua_pushboolean(L,
        k != NaraGame::Key::Unknown && NaraGame::Input::IsKeyDown(k));
    return 1;
}
static int LuaInputIsKeyPressed(lua_State* L) {
    NaraGame::Key k = LookupInputKey(luaL_checkstring(L, 1));
    // Second arg controls key-repeat firing; defaults to false so
    // the common "fire once per press" pattern just works.
    lua_pushboolean(L,
        k != NaraGame::Key::Unknown && NaraGame::Input::IsKeyPressed(k));
    return 1;
}
static int LuaInputIsKeyReleased(lua_State* L) {
    NaraGame::Key k = LookupInputKey(luaL_checkstring(L, 1));
    lua_pushboolean(L,
        k != NaraGame::Key::Unknown && NaraGame::Input::IsKeyReleased(k));
    return 1;
}
static int LuaInputMousePosition(lua_State* L) {
    const NaraGame::Vec2 p = NaraGame::Input::MousePosition();
    lua_pushnumber(L, p.x);
    lua_pushnumber(L, p.y);
    return 2;
}
static int LuaInputIsMouseDown(lua_State* L) {
    int btn = int(luaL_optinteger(L, 1, 0));
    lua_pushboolean(L,
        btn >= 0 && btn < int(NaraGame::MouseButton::Count) &&
        NaraGame::Input::IsMouseDown(NaraGame::MouseButton(btn)));
    return 1;
}
static int LuaInputIsMousePressed(lua_State* L) {
    int btn = int(luaL_optinteger(L, 1, 0));
    lua_pushboolean(L,
        btn >= 0 && btn < int(NaraGame::MouseButton::Count) &&
        NaraGame::Input::IsMousePressed(NaraGame::MouseButton(btn)));
    return 1;
}
static int LuaInputIsMouseReleased(lua_State* L) {
    int btn = int(luaL_optinteger(L, 1, 0));
    lua_pushboolean(L,
        btn >= 0 && btn < int(NaraGame::MouseButton::Count) &&
        NaraGame::Input::IsMouseReleased(NaraGame::MouseButton(btn)));
    return 1;
}
static int LuaInputMouseWheel(lua_State* L) {
    lua_pushnumber(L, NaraGame::Input::MouseWheelDelta());
    return 1;
}

static bool ParseGamepadButton(const char* name, NaraGame::GamepadButton& out) {
    static const std::pair<const char*, NaraGame::GamepadButton> values[] = {
        {"a", NaraGame::GamepadButton::A}, {"b", NaraGame::GamepadButton::B},
        {"x", NaraGame::GamepadButton::X}, {"y", NaraGame::GamepadButton::Y},
        {"left_shoulder", NaraGame::GamepadButton::LeftShoulder},
        {"right_shoulder", NaraGame::GamepadButton::RightShoulder},
        {"back", NaraGame::GamepadButton::Back}, {"start", NaraGame::GamepadButton::Start},
        {"left_stick", NaraGame::GamepadButton::LeftStick},
        {"right_stick", NaraGame::GamepadButton::RightStick},
        {"dpad_up", NaraGame::GamepadButton::DpadUp},
        {"dpad_down", NaraGame::GamepadButton::DpadDown},
        {"dpad_left", NaraGame::GamepadButton::DpadLeft},
        {"dpad_right", NaraGame::GamepadButton::DpadRight}};
    for (const auto& value : values) if (std::strcmp(name, value.first) == 0) {
        out = value.second; return true;
    }
    return false;
}
static bool ParseGamepadAxis(const char* name, NaraGame::GamepadAxis& out) {
    static const std::pair<const char*, NaraGame::GamepadAxis> values[] = {
        {"left_x", NaraGame::GamepadAxis::LeftX}, {"left_y", NaraGame::GamepadAxis::LeftY},
        {"right_x", NaraGame::GamepadAxis::RightX}, {"right_y", NaraGame::GamepadAxis::RightY},
        {"left_trigger", NaraGame::GamepadAxis::LeftTrigger},
        {"right_trigger", NaraGame::GamepadAxis::RightTrigger}};
    for (const auto& value : values) if (std::strcmp(name, value.first) == 0) {
        out = value.second; return true;
    }
    return false;
}
static int LuaInputGamepadConnected(lua_State* L) {
    lua_pushboolean(L, NaraGame::Input::IsGamepadConnected(int(luaL_optinteger(L, 1, 1)) - 1));
    return 1;
}
static int LuaInputGamepadButton(lua_State* L, int mode) {
    const int pad = int(luaL_optinteger(L, 1, 1)) - 1;
    NaraGame::GamepadButton button{};
    if (!ParseGamepadButton(luaL_checkstring(L, 2), button)) {
        lua_pushboolean(L, false); return 1;
    }
    const bool value = mode == 0 ? NaraGame::Input::IsGamepadDown(pad, button)
                     : mode == 1 ? NaraGame::Input::IsGamepadPressed(pad, button)
                                 : NaraGame::Input::IsGamepadReleased(pad, button);
    lua_pushboolean(L, value); return 1;
}
static int LuaInputGamepadDown(lua_State* L) { return LuaInputGamepadButton(L, 0); }
static int LuaInputGamepadPressed(lua_State* L) { return LuaInputGamepadButton(L, 1); }
static int LuaInputGamepadReleased(lua_State* L) { return LuaInputGamepadButton(L, 2); }
static int LuaInputGamepadAxis(lua_State* L) {
    const int pad = int(luaL_optinteger(L, 1, 1)) - 1;
    NaraGame::GamepadAxis axis{};
    if (!ParseGamepadAxis(luaL_checkstring(L, 2), axis)) {
        lua_pushnumber(L, 0.0); return 1;
    }
    lua_pushnumber(L, NaraGame::Input::GamepadAxisValue(pad, axis)); return 1;
}

// Walks an entity's tree firing CallOnDestroy on every started
// ScriptComponent we encounter -- recursing children before the
// parent so scripts see the same teardown order Scene's destroy
// path itself uses. Used by the Lua `scene.destroy_entity` path
// so a runtime-spawned entity tree shuts down cleanly.
static void FireScriptDestroyTree(ScriptHost* host, Scene* scene,
                                  EntityId id) {
    if (!host || !scene) return;
    Entity* e = scene->Get(id);
    if (!e) return;
    for (EntityId childId : e->children) {
        FireScriptDestroyTree(host, scene, childId);
    }
    if (auto* sc = e->GetComponent<ScriptComponent>()) {
        // OnDisable runs first when the entity was alive +
        // enabled -- mirrors the editor-side
        // NotifyScriptDestroyForEntity ordering.
        if (sc->lastSeenEnabled) {
            host->CallOnDisable(e->name, sc->entryFunction);
            sc->lastSeenEnabled = false;
        }
        if (sc->started) {
            host->CallOnDestroy(e->name, sc->entryFunction);
            sc->started = false;
        }
    }
}

// scene.create_entity / destroy_entity / find / entity_count /
// all_entities. Lets scripts spawn + tear down entities at
// runtime; every callback respects the bound Scene's invariants
// (auto-added TransformComponent, parent / child wiring,
// OnDestroy ordering).
static int LuaSceneCreateEntity(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) return 0;
    const char* name       = luaL_optstring(L, 1, "Entity");
    const char* parentName = luaL_optstring(L, 2, nullptr);
    Scene* scene = host->BoundScene();
    // Optional second arg names the parent. An empty / unknown
    // parent name silently falls through to creating a root --
    // the call still succeeds so a script that doesn't care
    // about hierarchy keeps reading like `scene.create_entity
    // "Foo"`.
    EntityId parentId = kInvalidEntityId;
    if (parentName && parentName[0] != '\0') {
        Entity* p = scene->FindByName(parentName);
        if (p) parentId = p->id;
    }
    EntityId id = scene->CreateEntity(name, parentId);
    Entity* e = scene->Get(id);
    lua_pushstring(L, e ? e->name.c_str() : "");
    return 1;
}
static int LuaSceneDestroyEntity(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    Scene* scene = host->BoundScene();
    Entity* e = scene->FindByName(luaL_checkstring(L, 1));
    if (!e) { lua_pushboolean(L, 0); return 1; }
    const EntityId id = e->id;
    FireScriptDestroyTree(host, scene, id);
    scene->DestroyEntity(id);
    lua_pushboolean(L, 1);
    return 1;
}
static int LuaSceneFind(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    Scene* scene = host ? host->BoundScene() : nullptr;
    lua_pushboolean(L,
        scene && scene->FindByName(luaL_checkstring(L, 1)) != nullptr);
    return 1;
}
static int LuaSceneEntityCount(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    Scene* scene = host ? host->BoundScene() : nullptr;
    int count = 0;
    if (scene) {
        // Walk the root list + recurse; mirrors what
        // CollectAllEntities does in EditorApp without pulling
        // that helper into the host.
        std::vector<EntityId> stack(scene->Roots().begin(),
                                    scene->Roots().end());
        while (!stack.empty()) {
            EntityId id = stack.back(); stack.pop_back();
            Entity* e = scene->Get(id);
            if (!e) continue;
            ++count;
            for (EntityId childId : e->children) stack.push_back(childId);
        }
    }
    lua_pushinteger(L, count);
    return 1;
}
// scene.broadcast(method, ...) -> int. Calls the matching
// lifecycle-style handler on every enabled entity that carries
// a ScriptComponent. Method-name resolution mirrors the M6c5
// rule: try `<entryFunction>_<method>` first, fall back to the
// bare global `On<method>`. Receivers get `(entityName, ...)`
// with the broadcast's caller-supplied trailing args verbatim.
// Returns the number of dispatches that completed without a
// Lua error.
static int LuaSceneBroadcast(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushinteger(L, 0); return 1;
    }
    const char* method = luaL_checkstring(L, 1);
    const int numArgs  = lua_gettop(L) - 1;
    const int argBase  = 2;  // Lua positions argBase..argBase+numArgs-1
    Scene* scene = host->BoundScene();
    int dispatched = 0;
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        for (EntityId childId : e->children) stack.push_back(childId);
        if (!e->enabled) continue;
        auto* sc = e->GetComponent<ScriptComponent>();
        if (!sc) continue;
        // Resolve the target function name through the same
        // entry-prefixed-then-bare-global rule as
        // PushLifecycleHook in CallOn*.
        std::string fn;
        if (!sc->entryFunction.empty()) {
            const std::string entryName =
                sc->entryFunction + "_" + method;
            lua_getglobal(L, entryName.c_str());
            if (lua_isfunction(L, -1)) {
                fn = entryName;
            } else {
                lua_pop(L, 1);
            }
        }
        if (fn.empty()) {
            const std::string bare = std::string("On") + method;
            lua_getglobal(L, bare.c_str());
            if (!lua_isfunction(L, -1)) {
                lua_pop(L, 1);
                continue;
            }
            fn = bare;
        }
        // Push the receiver's entity name + replay the trailing
        // args from the original call. lua_pushvalue copies the
        // stack slot so each loop iteration gets a fresh
        // duplicate.
        lua_pushstring(L, e->name.c_str());
        for (int i = 0; i < numArgs; ++i) {
            lua_pushvalue(L, argBase + i);
        }
        // Track the dispatching entity so a callee that calls
        // scene.destroy_self() targets the right one.
        host->SetDispatchEntity(e->name);
        if (lua_pcall(L, 1 + numArgs, 0, 0) != LUA_OK) {
            const char* err = lua_tostring(L, -1);
            host->AppendLine("[lua-error] " + fn + ": " +
                             (err ? err : "<no message>"));
            lua_pop(L, 1);
        } else {
            ++dispatched;
        }
        host->SetDispatchEntity("");
    }
    lua_pushinteger(L, dispatched);
    return 1;
}

// Segment-vs-AABB slab method. Returns true + sets `tHit` in
// [0, 1] when the segment from (ox, oy) along (dx, dy) (with
// unit-length t spanning the segment endpoints) crosses the
// box. tHit = 0 means the origin already starts inside; we
// keep that so a ray fired from inside still reports a hit
// at distance 0.
static bool RaySegmentVsBox(float ox, float oy, float dx, float dy,
                            float minX, float minY,
                            float maxX, float maxY,
                            float& tHit) {
    float tmin = 0.0f;
    float tmax = 1.0f;
    auto Slab = [&](float origin, float dir,
                    float lo, float hi) -> bool {
        if (std::fabs(dir) < 1e-6f) {
            return origin >= lo && origin <= hi;
        }
        const float invD = 1.0f / dir;
        float t1 = (lo - origin) * invD;
        float t2 = (hi - origin) * invD;
        if (t1 > t2) std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
        return tmin <= tmax;
    };
    if (!Slab(ox, dx, minX, maxX)) return false;
    if (!Slab(oy, dy, minY, maxY)) return false;
    tHit = tmin;
    return true;
}

// M7c15: Segment-vs-OBB. Transforms the ray into the box's
// local frame (translate by -centre, rotate by -theta) so the
// existing slab test works as if the box were axis-aligned.
// tHit is parameter-space along the original segment, which is
// invariant under that rigid transform, so the value returned
// is correct in world space too.
static bool RaySegmentVsObb(float ox, float oy, float dx, float dy,
                            float bcx, float bcy,
                            float halfX, float halfY,
                            float cosR, float sinR,
                            float& tHit) {
    const float relOx = ox - bcx;
    const float relOy = oy - bcy;
    const float localOx =  cosR * relOx + sinR * relOy;
    const float localOy = -sinR * relOx + cosR * relOy;
    const float localDx =  cosR * dx + sinR * dy;
    const float localDy = -sinR * dx + cosR * dy;
    return RaySegmentVsBox(localOx, localOy, localDx, localDy,
                           -halfX, -halfY, halfX, halfY, tHit);
}

// M7c15: SAT for an axis-aligned query box against a rotated
// target box. Four candidate axes (query X / Y + target's
// rotated X / Y); any separating axis means no overlap.
static bool AabbVsObb(float qMinX, float qMaxX,
                      float qMinY, float qMaxY,
                      float bcx, float bcy,
                      float halfX, float halfY,
                      float cosR, float sinR) {
    const float qcx = (qMinX + qMaxX) * 0.5f;
    const float qcy = (qMinY + qMaxY) * 0.5f;
    const float qhx = (qMaxX - qMinX) * 0.5f;
    const float qhy = (qMaxY - qMinY) * 0.5f;
    auto Project = [](float cx, float cy,
                      float hX, float hY,
                      float xAxX, float xAxY,
                      float yAxX, float yAxY,
                      float ax, float ay,
                      float& outMin, float& outMax) {
        const float centerProj = cx * ax + cy * ay;
        const float xExt = hX * std::fabs(xAxX * ax + xAxY * ay);
        const float yExt = hY * std::fabs(yAxX * ax + yAxY * ay);
        const float ext = xExt + yExt;
        outMin = centerProj - ext;
        outMax = centerProj + ext;
    };
    const float axes[4][2] = {
        { 1.0f, 0.0f },           // query X
        { 0.0f, 1.0f },           // query Y
        {  cosR,  sinR },         // target X
        { -sinR,  cosR },         // target Y
    };
    for (int i = 0; i < 4; ++i) {
        float qMin, qMax, bMin, bMax;
        Project(qcx, qcy, qhx, qhy,
                1.0f, 0.0f, 0.0f, 1.0f,
                axes[i][0], axes[i][1], qMin, qMax);
        Project(bcx, bcy, halfX, halfY,
                cosR, sinR, -sinR, cosR,
                axes[i][0], axes[i][1], bMin, bMax);
        if (qMax < bMin || bMax < qMin) return false;
    }
    return true;
}

// Segment-vs-circle. Standard quadratic; returns the nearest
// non-negative root inside [0, 1]. Inside-the-circle origin
// reports tHit = 0 the same way the box variant does.
static bool RaySegmentVsCircle(float ox, float oy, float dx, float dy,
                               float cx, float cy, float r,
                               float& tHit) {
    const float fx = ox - cx;
    const float fy = oy - cy;
    if (fx * fx + fy * fy <= r * r) { tHit = 0.0f; return true; }
    const float a = dx * dx + dy * dy;
    const float b = 2.0f * (fx * dx + fy * dy);
    const float c = fx * fx + fy * fy - r * r;
    const float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return false;
    const float s = std::sqrt(disc);
    const float t1 = (-b - s) / (2.0f * a);
    const float t2 = (-b + s) / (2.0f * a);
    if (t1 >= 0.0f && t1 <= 1.0f) { tHit = t1; return true; }
    if (t2 >= 0.0f && t2 <= 1.0f) { tHit = t2; return true; }
    return false;
}

// scene.raycast(x0, y0, x1, y1, exclude?) -> (name, hx, hy, distance).
// Walks every enabled entity that carries a Box or Circle
// collider, returns the nearest hit's entity name + hit point
// + distance from the origin. Misses return just "" so callers
// can write `if scene.raycast(...) ~= "" then`. Treats the
// 4-arg form as a finite segment from (x0, y0) to (x1, y1) --
// for unbounded rays the caller can scale (x1, y1) far away
// from the origin. Optional 5th arg names an entity to skip --
// the common case is a ground-check raycast that starts inside
// the caller's own collider; passing `self` here makes the raycast
// see through the caller instead of always reporting itself as the
// nearest hit.
static int LuaSceneRaycast(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushstring(L, ""); return 1;
    }
    const float x0 = float(luaL_checknumber(L, 1));
    const float y0 = float(luaL_checknumber(L, 2));
    const float x1 = float(luaL_checknumber(L, 3));
    const float y1 = float(luaL_checknumber(L, 4));
    const char* excludeName = (lua_gettop(L) >= 5 && lua_isstring(L, 5))
        ? lua_tostring(L, 5) : nullptr;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    Scene* scene = host->BoundScene();
    const Entity* bestE = nullptr;
    float bestT = 2.0f;  // any real hit has tHit <= 1
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        for (EntityId childId : e->children) stack.push_back(childId);
        if (!e->enabled) continue;
        if (excludeName && e->name == excludeName) continue;
        auto* tr = e->GetComponent<TransformComponent>();
        if (!tr) continue;
        auto* bc = e->GetComponent<BoxColliderComponent>();
        auto* cc = e->GetComponent<CircleColliderComponent>();
        auto* tm = e->GetComponent<TilemapComponent>();
        if (!bc && !cc && !tm) continue;
        const float rotRad = tr->rotation
            * 3.14159265358979323846f / 180.0f;
        const float cosR = std::cos(rotRad);
        const float sinR = std::sin(rotRad);
        if (bc) {
            const float halfX = bc->size.x * 0.5f * tr->scale.x;
            const float halfY = bc->size.y * 0.5f * tr->scale.y;
            const float cx    = tr->position.x + bc->offset.x;
            const float cy    = tr->position.y + bc->offset.y;
            float tHit = 0.0f;
            if (RaySegmentVsObb(x0, y0, dx, dy,
                                cx, cy, halfX, halfY,
                                cosR, sinR, tHit) && tHit < bestT) {
                bestT = tHit;
                bestE = e;
            }
        }
        if (cc) {
            const float scaleAvg =
                (tr->scale.x + tr->scale.y) * 0.5f;
            const float cx = tr->position.x + cc->offset.x;
            const float cy = tr->position.y + cc->offset.y;
            const float r  = cc->radius * scaleAvg;
            float tHit = 0.0f;
            if (RaySegmentVsCircle(x0, y0, dx, dy, cx, cy, r, tHit) &&
                tHit < bestT) {
                bestT = tHit;
                bestE = e;
            }
        }
        // Tilemap cells synthesise their own colliders for the
        // physics pass (see EditorApp::CollectColliders). Test them
        // here too so a script's isGrounded raycast against a
        // Tilemap-based ground actually reports a hit.
        if (tm) {
            AssetDatabase* db = host->BoundAssetDatabase();
            TilesetAsset* ts = db ? db->GetTileset(tm->tileset) : nullptr;
            if (ts) {
                float cellW = 1.0f, cellH = 1.0f;
                if (const auto* texEntry = db->FindByGuid(ts->texture)) {
                    TextureImportSettings imp;
                    imp.FromJson(texEntry->importSettings);
                    cellW = float(ts->cellPixelW) / imp.pixelsPerUnit;
                    cellH = float(ts->cellPixelH) / imp.pixelsPerUnit;
                }
                // Transform.scale stretches cell size AND spacing
                // (mirrors EditorApp's collider synthesis).
                cellW *= tr->scale.x;
                cellH *= tr->scale.y;
                if (std::abs(cellW) > 1e-4f &&
                    std::abs(cellH) > 1e-4f) {
                    const float halfX = std::abs(cellW) * 0.5f;
                    const float halfY = std::abs(cellH) * 0.5f;
                    for (const auto& kv : tm->cells) {
                        auto tIt = ts->tiles.find(kv.second);
                        if (tIt == ts->tiles.end()) continue;
                        if (!tIt->second.collides &&
                            !tIt->second.isTrigger) continue;
                        const int gx = kv.first.first;
                        const int gy = kv.first.second;
                        const float lx = (float(gx) + 0.5f) * cellW;
                        const float ly = (float(gy) + 0.5f) * cellH;
                        const float wx = tr->position.x +
                            cosR * lx - sinR * ly;
                        const float wy = tr->position.y +
                            sinR * lx + cosR * ly;
                        float tHit = 0.0f;
                        if (RaySegmentVsObb(x0, y0, dx, dy,
                                            wx, wy, halfX, halfY,
                                            cosR, sinR, tHit) &&
                            tHit < bestT) {
                            bestT = tHit;
                            bestE = e;
                        }
                    }
                }
            }
        }
    }
    if (!bestE) { lua_pushstring(L, ""); return 1; }
    const float hx   = x0 + dx * bestT;
    const float hy   = y0 + dy * bestT;
    const float dist = std::sqrt(dx * dx + dy * dy) * bestT;
    lua_pushstring(L, bestE->name.c_str());
    lua_pushnumber(L, hx);
    lua_pushnumber(L, hy);
    lua_pushnumber(L, dist);
    return 4;
}

// scene.overlap_box(cx, cy, w, h) -> table of entity names.
// Tests a virtual world-space AABB centred at (cx, cy) with
// full size (w, h) against every enabled entity that carries a
// Box or Circle collider. Useful for area-of-effect queries
// (explosion, AoE buff, trigger sensor) that don't need to be
// attached to a permanent entity.
static int LuaSceneOverlapBox(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_newtable(L);
    if (!host || !host->BoundScene()) return 1;
    const float cx = float(luaL_checknumber(L, 1));
    const float cy = float(luaL_checknumber(L, 2));
    const float w  = float(luaL_checknumber(L, 3));
    const float h  = float(luaL_checknumber(L, 4));
    const float minX = cx - w * 0.5f;
    const float maxX = cx + w * 0.5f;
    const float minY = cy - h * 0.5f;
    const float maxY = cy + h * 0.5f;
    Scene* scene = host->BoundScene();
    int idx = 1;
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        for (EntityId childId : e->children) stack.push_back(childId);
        if (!e->enabled) continue;
        auto* tr = e->GetComponent<TransformComponent>();
        if (!tr) continue;
        auto* bc = e->GetComponent<BoxColliderComponent>();
        auto* cc = e->GetComponent<CircleColliderComponent>();
        if (!bc && !cc) continue;
        bool hit = false;
        if (bc) {
            const float halfX = bc->size.x * 0.5f * tr->scale.x;
            const float halfY = bc->size.y * 0.5f * tr->scale.y;
            const float ex = tr->position.x + bc->offset.x;
            const float ey = tr->position.y + bc->offset.y;
            const float rotRad = tr->rotation
                * 3.14159265358979323846f / 180.0f;
            const float cosR = std::cos(rotRad);
            const float sinR = std::sin(rotRad);
            hit = AabbVsObb(minX, maxX, minY, maxY,
                            ex, ey, halfX, halfY, cosR, sinR);
        } else {
            const float scaleAvg =
                (tr->scale.x + tr->scale.y) * 0.5f;
            const float ex = tr->position.x + cc->offset.x;
            const float ey = tr->position.y + cc->offset.y;
            const float r  = cc->radius * scaleAvg;
            const float qx = std::clamp(ex, minX, maxX);
            const float qy = std::clamp(ey, minY, maxY);
            const float ddx = ex - qx;
            const float ddy = ey - qy;
            hit = (ddx * ddx + ddy * ddy) <= r * r;
        }
        if (hit) {
            lua_pushstring(L, e->name.c_str());
            lua_rawseti(L, -2, idx++);
        }
    }
    return 1;
}

// scene.find_path(sx, sy, ex, ey [, smooth]) -> table of
// {x, y} world points (or nil on failure). M7c29: 8-directional
// A* with octile heuristic running over the first Tilemap-
// with-Tileset the scene contains. Solid Box tiles
// (collides=true, isTrigger=false, shape=Box) block;
// everything else -- empty cells, triggers, OneWay, slopes --
// is walkable. Path includes the start cell, the goal cell,
// and every step in between (cell-centre world coords).
//
// M7c30: `smooth` (default true) post-processes the raw A*
// cell-path with a line-of-sight "string pulling" pass --
// from each kept waypoint we scan forward for the farthest
// later waypoint reachable by a straight line that touches
// only walkable cells, then drop everything between. Cuts
// the average waypoint count by 3-4x for open levels +
// matches what a hand-authored patrol route would look like.
// Pass `smooth=false` to get the raw zig-zag cell path for
// debugging.
//
// Cell coords use the tilemap's local frame -- a rotated
// tilemap's pathfinder still talks in unrotated cell indices,
// which is correct for grid-based movement; callers walking
// rotated terrain should re-rotate waypoints themselves.
//
// Bounded at 50k node expansions -- enough for a 100x100 fully-
// open grid; pathological mazes that exhaust it return nil so a
// Lua loop never freezes the editor.
static int LuaSceneFindPath(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    Scene* scene = host ? host->BoundScene() : nullptr;
    AssetDatabase* db = host ? host->BoundAssetDatabase() : nullptr;
    if (!scene || !db) { lua_pushnil(L); return 1; }
    const float sx = float(luaL_checknumber(L, 1));
    const float sy = float(luaL_checknumber(L, 2));
    const float ex = float(luaL_checknumber(L, 3));
    const float ey = float(luaL_checknumber(L, 4));
    // M7c30: smooth defaults to true so callers get the
    // post-processed path without naming the option; pass
    // false to inspect the raw A* cell path.
    bool smooth = true;
    if (lua_gettop(L) >= 5 && !lua_isnoneornil(L, 5)) {
        smooth = lua_toboolean(L, 5) != 0;
    }
    TilemapComponent* tm = nullptr;
    TransformComponent* tmTr = nullptr;
    TilesetAsset* ts = nullptr;
    float cellW = 1.0f, cellH = 1.0f;
    {
        std::vector<EntityId> stack(scene->Roots().begin(),
                                     scene->Roots().end());
        while (!stack.empty()) {
            EntityId id = stack.back(); stack.pop_back();
            Entity* e = scene->Get(id);
            if (!e) continue;
            for (EntityId childId : e->children) stack.push_back(childId);
            if (!e->enabled) continue;
            auto* trC = e->GetComponent<TransformComponent>();
            auto* tmC = e->GetComponent<TilemapComponent>();
            if (!trC || !tmC) continue;
            TilesetAsset* tsC = db->GetTileset(tmC->tileset);
            if (!tsC) continue;
            tm = tmC;
            tmTr = trC;
            ts = tsC;
            if (const auto* texEntry = db->FindByGuid(ts->texture)) {
                TextureImportSettings imp;
                imp.FromJson(texEntry->importSettings);
                cellW = float(ts->cellPixelW) / imp.pixelsPerUnit;
                cellH = float(ts->cellPixelH) / imp.pixelsPerUnit;
            }
            // Transform.scale stretches the walkability grid the
            // same way rendering / colliders stretch.
            cellW *= trC->scale.x;
            cellH *= trC->scale.y;
            break;
        }
    }
    if (!tm || !ts ||
        std::abs(cellW) < 1e-4f || std::abs(cellH) < 1e-4f) {
        lua_pushnil(L); return 1;
    }
    auto WorldToCell = [&](float wx, float wy,
                            int& gx, int& gy) {
        const float lx = (wx - tmTr->position.x) / cellW;
        const float ly = (wy - tmTr->position.y) / cellH;
        gx = int(std::floor(lx));
        gy = int(std::floor(ly));
    };
    auto IsWalkable = [&](int gx, int gy) -> bool {
        auto it = tm->cells.find({gx, gy});
        if (it == tm->cells.end()) return true;
        auto tIt = ts->tiles.find(it->second);
        if (tIt == ts->tiles.end()) return true;
        if (!tIt->second.collides) return true;
        if (tIt->second.isTrigger) return true;
        if (tIt->second.shape == TileColliderShape::Box) return false;
        return true;
    };
    int sgx, sgy, egx, egy;
    WorldToCell(sx, sy, sgx, sgy);
    WorldToCell(ex, ey, egx, egy);
    if (!IsWalkable(sgx, sgy) || !IsWalkable(egx, egy)) {
        lua_pushnil(L); return 1;
    }
    struct Node {
        int x, y;
        float g, f;
    };
    struct NodeCmp {
        bool operator()(const Node& a, const Node& b) const {
            return a.f > b.f;
        }
    };
    auto Key = [](int x, int y) -> int64_t {
        return (int64_t(x) << 32) |
               int64_t(uint32_t(y));
    };
    auto H = [&](int x, int y) -> float {
        const float dx = float(std::abs(x - egx));
        const float dy = float(std::abs(y - egy));
        return std::max(dx, dy) +
               (std::sqrt(2.0f) - 1.0f) * std::min(dx, dy);
    };
    std::priority_queue<Node, std::vector<Node>, NodeCmp> open;
    std::unordered_map<int64_t,
        std::pair<int, int>> cameFrom;
    std::unordered_map<int64_t, float> gScore;
    gScore[Key(sgx, sgy)] = 0.0f;
    open.push({sgx, sgy, 0.0f, H(sgx, sgy)});
    static const int kDx[8] = { 1, -1, 0, 0,  1,  1, -1, -1 };
    static const int kDy[8] = { 0, 0, 1, -1,  1, -1,  1, -1 };
    int iter = 0;
    const int kMaxIter = 50000;
    bool found = false;
    while (!open.empty() && iter++ < kMaxIter) {
        Node curr = open.top(); open.pop();
        const int64_t cKey = Key(curr.x, curr.y);
        auto gIt = gScore.find(cKey);
        if (gIt != gScore.end() && curr.g > gIt->second + 1e-4f) {
            continue;  // stale entry
        }
        if (curr.x == egx && curr.y == egy) {
            found = true; break;
        }
        for (int k = 0; k < 8; ++k) {
            const int nx = curr.x + kDx[k];
            const int ny = curr.y + kDy[k];
            if (!IsWalkable(nx, ny)) continue;
            if (k >= 4) {
                if (!IsWalkable(curr.x + kDx[k], curr.y)) continue;
                if (!IsWalkable(curr.x, curr.y + kDy[k])) continue;
            }
            const float cost = (k < 4)
                ? 1.0f : std::sqrt(2.0f);
            const float tg = curr.g + cost;
            const int64_t nKey = Key(nx, ny);
            auto nIt = gScore.find(nKey);
            if (nIt == gScore.end() || tg < nIt->second) {
                gScore[nKey] = tg;
                cameFrom[nKey] = { curr.x, curr.y };
                open.push({ nx, ny, tg, tg + H(nx, ny) });
            }
        }
    }
    if (!found) { lua_pushnil(L); return 1; }
    std::vector<std::pair<int, int>> path;
    int cx2 = egx, cy2 = egy;
    while (!(cx2 == sgx && cy2 == sgy)) {
        path.push_back({ cx2, cy2 });
        auto cfIt = cameFrom.find(Key(cx2, cy2));
        if (cfIt == cameFrom.end()) break;
        cx2 = cfIt->second.first;
        cy2 = cfIt->second.second;
    }
    path.push_back({ sgx, sgy });
    std::reverse(path.begin(), path.end());
    // M7c30: line-of-sight string pulling. Walk the cell line
    // between two world points at sub-cell granularity + reject
    // the segment the moment any sampled cell is blocked.
    // Sub-cell step (= 0.25 cell) keeps the test conservative
    // against thin diagonal gaps without exploding sample count.
    auto LineOfSight = [&](float x0, float y0,
                           float x1, float y1) -> bool {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float dist = std::sqrt(dx * dx + dy * dy);
        if (dist < 1e-6f) {
            int gx, gy;
            WorldToCell(x0, y0, gx, gy);
            return IsWalkable(gx, gy);
        }
        const float step =
            std::min(std::abs(cellW), std::abs(cellH)) * 0.25f;
        const int nSteps = std::max(1,
            int(std::ceil(dist / step)));
        int lastGx = INT_MIN, lastGy = INT_MIN;
        for (int i = 0; i <= nSteps; ++i) {
            const float t = float(i) / float(nSteps);
            const float wx = x0 + dx * t;
            const float wy = y0 + dy * t;
            int gx, gy;
            WorldToCell(wx, wy, gx, gy);
            if (gx != lastGx || gy != lastGy) {
                if (!IsWalkable(gx, gy)) return false;
                lastGx = gx; lastGy = gy;
            }
        }
        return true;
    };
    auto CellWorldX = [&](int g) {
        return tmTr->position.x + (float(g) + 0.5f) * cellW;
    };
    auto CellWorldY = [&](int g) {
        return tmTr->position.y + (float(g) + 0.5f) * cellH;
    };
    std::vector<std::pair<int, int>> outPath;
    if (smooth && path.size() >= 2) {
        outPath.push_back(path[0]);
        size_t i = 0;
        while (i + 1 < path.size()) {
            // Walk j from the end backwards -- first j with
            // LoS from path[i] wins, so we always skip as far
            // ahead as possible per iteration.
            size_t j = path.size() - 1;
            while (j > i + 1) {
                const float x0 = CellWorldX(path[i].first);
                const float y0 = CellWorldY(path[i].second);
                const float x1 = CellWorldX(path[j].first);
                const float y1 = CellWorldY(path[j].second);
                if (LineOfSight(x0, y0, x1, y1)) break;
                --j;
            }
            outPath.push_back(path[j]);
            i = j;
        }
    } else {
        outPath = path;
    }
    lua_createtable(L, int(outPath.size()), 0);
    for (size_t i = 0; i < outPath.size(); ++i) {
        const float wx = CellWorldX(outPath[i].first);
        const float wy = CellWorldY(outPath[i].second);
        lua_createtable(L, 0, 2);
        lua_pushnumber(L, wx);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, wy);
        lua_setfield(L, -2, "y");
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

// audio.play(path_or_guid [, volume]) -> bool. M8c2 XAudio2-
// backed playback -- many overlapping voices, optional
// volume in [0, 1] (default 1).
//
// Three input flavours, detected automatically:
//   - 36-char dashed GUID (e.g. "a1b2c3d4-e5f6-...") -> M8c4
//     asset-DB lookup. The GUID must point at an Audio
//     asset (.wav/.ogg/.mp3); any other type returns false.
//     This is the recommended form for scenes that survive
//     a file rename / move because GUID is stable.
//   - Absolute path ("C:\\..." / "/...") -> used directly.
//   - Relative path ("Sounds/coin.wav") -> resolved against
//     the project's Assets directory.
//
// Honest failure semantics survive M8c2: missing files,
// wrong-type GUIDs, malformed WAVs all return false.
static int LuaAudioPlay(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    AssetDatabase* db = host ? host->BoundAssetDatabase() : nullptr;
    const char* arg = luaL_checkstring(L, 1);
    float volume = 1.0f;
    if (lua_gettop(L) >= 2 && !lua_isnoneornil(L, 2)) {
        volume = float(luaL_checknumber(L, 2));
    }
    std::string resolved = arg;
    // M10c4: tracks the Assets/-relative path so the pak vfs
    // hook below can ReadFromPak before falling back to disk.
    // Empty means the input was an absolute path the user
    // typed in (rare; keeps the legacy disk-only behaviour
    // for those cases).
    std::string relForVfs;
    // M8c4 GUID detection: 36 chars + dashes at the
    // canonical positions (8, 13, 18, 23). Cheap, no false
    // positives in practice (real paths have slashes /
    // extensions in those positions).
    auto looksLikeGuid = [](const std::string& s) {
        if (s.size() != 36) return false;
        return s[8] == '-' && s[13] == '-' &&
               s[18] == '-' && s[23] == '-';
    };
    if (looksLikeGuid(resolved) && db) {
        AssetGuid guid = AssetGuid::FromString(resolved);
        if (!guid.IsValid()) {
            lua_pushboolean(L, 0); return 1;
        }
        const AssetEntry* entry = db->FindByGuid(guid);
        if (!entry || entry->typeName != "Audio") {
            lua_pushboolean(L, 0); return 1;
        }
        const std::string& root = db->AssetsRoot();
        const char sep =
            (!root.empty() &&
             (root.back() == '/' || root.back() == '\\'))
                ? '\0' : '/';
        resolved = root;
        if (sep) resolved.push_back(sep);
        resolved.append(entry->relPath);
        relForVfs = entry->relPath;
    } else {
        const bool isAbs =
            (resolved.size() >= 2 && resolved[1] == ':') ||
            (!resolved.empty() && (resolved[0] == '/' ||
                                     resolved[0] == '\\'));
        if (!isAbs && db) {
            relForVfs = arg;
            const std::string& root = db->AssetsRoot();
            if (!root.empty()) {
                const char sep =
                    (root.back() == '/' || root.back() == '\\')
                        ? '\0' : '/';
                std::string joined = root;
                if (sep) joined.push_back(sep);
                joined.append(arg);
                resolved = std::move(joined);
            }
        }
    }
    // M10c4 VFS hook. When an in-memory pak is mounted +
    // covers this asset, decode it straight from the pak so a
    // pak-only standalone (no extracted Assets/) still plays
    // the sound. Audio::PlayFromMemory caches by relForVfs, so
    // the next play of the same clip skips re-decode just like
    // the disk path. Streaming music (audio.play_music) stays
    // disk-bound; only one-shot SFX is on the vfs path today.
    if (IsPakMounted() && !relForVfs.empty()) {
        std::vector<uint8_t> bytes;
        if (ReadFromPak(relForVfs, bytes) && !bytes.empty()) {
            std::string ext;
            const size_t dot = relForVfs.find_last_of('.');
            if (dot != std::string::npos) ext = relForVfs.substr(dot + 1);
            if (Audio::PlayFromMemory(relForVfs, bytes.data(),
                                       bytes.size(), ext, volume)) {
                lua_pushboolean(L, 1);
                return 1;
            }
        }
    }
    const bool ok = Audio::Play(resolved, volume);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// audio.stop() -> nil. Silences the currently-playing voice.
static int LuaAudioStop(lua_State* L) {
    (void)L;
    Audio::Stop();
    return 0;
}

// audio.play_music(path_or_guid [, volume [, loop]]) -> bool.
// M8c5 chunk-streamed music. WAV + OGG accepted; the file
// is decoded into a small ring buffer rather than loaded
// whole, so a multi-minute soundtrack stays out of the SFX
// cache. The same GUID / absolute-path / project-relative
// resolution audio.play uses applies here.
static int LuaAudioPlayMusic(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    AssetDatabase* db = host ? host->BoundAssetDatabase() : nullptr;
    const char* arg = luaL_checkstring(L, 1);
    float volume = 1.0f;
    bool  loop   = false;
    if (lua_gettop(L) >= 2 && !lua_isnoneornil(L, 2)) {
        volume = float(luaL_checknumber(L, 2));
    }
    if (lua_gettop(L) >= 3 && !lua_isnoneornil(L, 3)) {
        loop = lua_toboolean(L, 3) != 0;
    }
    std::string resolved = arg;
    auto looksLikeGuid = [](const std::string& s) {
        if (s.size() != 36) return false;
        return s[8] == '-' && s[13] == '-' &&
               s[18] == '-' && s[23] == '-';
    };
    if (looksLikeGuid(resolved) && db) {
        AssetGuid guid = AssetGuid::FromString(resolved);
        if (!guid.IsValid()) { lua_pushboolean(L, 0); return 1; }
        const AssetEntry* entry = db->FindByGuid(guid);
        if (!entry || entry->typeName != "Audio") {
            lua_pushboolean(L, 0); return 1;
        }
        const std::string& root = db->AssetsRoot();
        const char sep = (!root.empty() &&
            (root.back() == '/' || root.back() == '\\'))
                ? '\0' : '/';
        resolved = root;
        if (sep) resolved.push_back(sep);
        resolved.append(entry->relPath);
    } else {
        const bool isAbs =
            (resolved.size() >= 2 && resolved[1] == ':') ||
            (!resolved.empty() && (resolved[0] == '/' ||
                                     resolved[0] == '\\'));
        if (!isAbs && db) {
            const std::string& root = db->AssetsRoot();
            if (!root.empty()) {
                const char sep =
                    (root.back() == '/' || root.back() == '\\')
                        ? '\0' : '/';
                std::string joined = root;
                if (sep) joined.push_back(sep);
                joined.append(arg);
                resolved = std::move(joined);
            }
        }
    }
    const bool ok = Audio::PlayMusic(resolved, volume, loop);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// audio.stop_music() -> nil. Tears the active music stream
// down + closes its decoder handle.
static int LuaAudioStopMusic(lua_State* L) {
    (void)L;
    Audio::StopMusic();
    return 0;
}

// audio.set_bus_volume(name, volume) -> bool.
// audio.get_bus_volume(name) -> number.
// `name` is "master" | "sfx" | "music". Unknown buses
// return false / nil so callers can probe support.
static bool ParseBus(const char* name, Audio::Bus& out) {
    if (!name) return false;
    if (std::strcmp(name, "master") == 0) {
        out = Audio::Bus::Master; return true;
    }
    if (std::strcmp(name, "sfx") == 0) {
        out = Audio::Bus::Sfx; return true;
    }
    if (std::strcmp(name, "music") == 0) {
        out = Audio::Bus::Music; return true;
    }
    return false;
}
static int LuaAudioSetBusVolume(lua_State* L) {
    Audio::Bus bus;
    if (!ParseBus(luaL_checkstring(L, 1), bus)) {
        lua_pushboolean(L, 0); return 1;
    }
    const float vol = float(luaL_checknumber(L, 2));
    Audio::SetBusVolume(bus, vol);
    lua_pushboolean(L, 1);
    return 1;
}
static int LuaAudioGetBusVolume(lua_State* L) {
    Audio::Bus bus;
    if (!ParseBus(luaL_checkstring(L, 1), bus)) {
        lua_pushnil(L); return 1;
    }
    lua_pushnumber(L, Audio::GetBusVolume(bus));
    return 1;
}

// M8c11 per-voice control. Same path / GUID resolution as
// audio.play. Returns the voice handle (number) on success;
// nil on failure -- maps to Lua's truthy / falsy in the
// natural way so `if h then ...` works.
static std::string ResolveAudioPath(ScriptHost* host,
                                     const char* arg);
static int LuaAudioSpawn(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* arg = luaL_checkstring(L, 1);
    float volume = 1.0f;
    if (lua_gettop(L) >= 2 && !lua_isnoneornil(L, 2)) {
        volume = float(luaL_checknumber(L, 2));
    }
    const std::string resolved = ResolveAudioPath(host, arg);
    if (resolved.empty()) { lua_pushnil(L); return 1; }
    const Audio::VoiceHandle h = Audio::Spawn(resolved, volume);
    if (h == 0) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, lua_Integer(h));
    return 1;
}
static int LuaAudioStopVoice(lua_State* L) {
    const lua_Integer h = luaL_checkinteger(L, 1);
    lua_pushboolean(L,
        Audio::StopVoice(Audio::VoiceHandle(h)) ? 1 : 0);
    return 1;
}
static int LuaAudioPauseVoice(lua_State* L) {
    const lua_Integer h = luaL_checkinteger(L, 1);
    lua_pushboolean(L,
        Audio::PauseVoice(Audio::VoiceHandle(h)) ? 1 : 0);
    return 1;
}
static int LuaAudioResumeVoice(lua_State* L) {
    const lua_Integer h = luaL_checkinteger(L, 1);
    lua_pushboolean(L,
        Audio::ResumeVoice(Audio::VoiceHandle(h)) ? 1 : 0);
    return 1;
}
static int LuaAudioSetVoiceVolume(lua_State* L) {
    const lua_Integer h   = luaL_checkinteger(L, 1);
    const float       vol = float(luaL_checknumber(L, 2));
    lua_pushboolean(L,
        Audio::SetVoiceVolume(Audio::VoiceHandle(h), vol)
            ? 1 : 0);
    return 1;
}
static int LuaAudioIsVoicePlaying(lua_State* L) {
    const lua_Integer h = luaL_checkinteger(L, 1);
    lua_pushboolean(L,
        Audio::IsVoicePlaying(Audio::VoiceHandle(h)) ? 1 : 0);
    return 1;
}

// M8c13 audio.play_positional(path_or_guid, vol, pan [, freq_ratio]).
// Same SFX cache path as audio.play, but the caller picks the
// stereo pan + (optional) pitch shift -- the building block for
// game-side doppler. freq_ratio defaults to 1.0 (no shift); the
// engine clamps to [0.25, 2.0]. Pan is in [-1, 1].
static int LuaAudioPlayPositional(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* arg = luaL_checkstring(L, 1);
    const float vol = float(luaL_checknumber(L, 2));
    const float pan = float(luaL_checknumber(L, 3));
    float freqRatio = 1.0f;
    if (lua_gettop(L) >= 4 && !lua_isnoneornil(L, 4)) {
        freqRatio = float(luaL_checknumber(L, 4));
    }
    const std::string resolved = ResolveAudioPath(host, arg);
    if (resolved.empty()) {
        lua_pushboolean(L, 0); return 1;
    }
    lua_pushboolean(L,
        Audio::PlayPositional(resolved, vol, pan, freqRatio) ? 1 : 0);
    return 1;
}
static int LuaAudioSetReverbWet(lua_State* L) {
    const float wet = float(luaL_checknumber(L, 1));
    Audio::SetReverbWet(wet);
    return 0;
}
static int LuaAudioGetReverbWet(lua_State* L) {
    lua_pushnumber(L, Audio::GetReverbWet());
    return 1;
}

// Path / GUID resolution used by spawn -- same rules audio.play
// applies. Returns an empty string on a missing GUID / wrong
// type GUID; the Spawn binding turns that into a nil result.
static std::string ResolveAudioPath(ScriptHost* host,
                                     const char* arg) {
    AssetDatabase* db = host ? host->BoundAssetDatabase() : nullptr;
    std::string resolved = arg ? arg : "";
    auto looksLikeGuid = [](const std::string& s) {
        if (s.size() != 36) return false;
        return s[8] == '-' && s[13] == '-' &&
               s[18] == '-' && s[23] == '-';
    };
    if (looksLikeGuid(resolved) && db) {
        AssetGuid guid = AssetGuid::FromString(resolved);
        if (!guid.IsValid()) return "";
        const AssetEntry* entry = db->FindByGuid(guid);
        if (!entry || entry->typeName != "Audio") return "";
        const std::string& root = db->AssetsRoot();
        const char sep = (!root.empty() &&
            (root.back() == '/' || root.back() == '\\'))
                ? '\0' : '/';
        std::string out = root;
        if (sep) out.push_back(sep);
        out.append(entry->relPath);
        return out;
    }
    const bool isAbs =
        (resolved.size() >= 2 && resolved[1] == ':') ||
        (!resolved.empty() && (resolved[0] == '/' ||
                                 resolved[0] == '\\'));
    if (!isAbs && db) {
        const std::string& root = db->AssetsRoot();
        if (!root.empty()) {
            const char sep =
                (root.back() == '/' || root.back() == '\\')
                    ? '\0' : '/';
            std::string joined = root;
            if (sep) joined.push_back(sep);
            joined.append(arg ? arg : "");
            return joined;
        }
    }
    return resolved;
}

// M9c3 particle.* helpers. Same FindByName + GetComponent
// pattern every other component-targeted API uses. A nil
// component lookup just returns the binding's failure value
// (false / 0) so a stale entity name doesn't raise.
static ParticleSystemComponent* FindParticleSystem(
        ScriptHost* host, const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<ParticleSystemComponent>();
}

// particle.emit(entity, count?) -> int actually emitted.
// Pulls the entity's Transform position, samples the same
// range fields the auto-emit path uses, and fills slots
// directly into the live pool until either `count` slots are
// taken or the pool's maxParticles cap is reached. count
// defaults to 1; emission Rate / playOnStart / loop are
// untouched -- this is an extra burst on top of whatever the
// component is already doing.
static int LuaParticleEmit(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    int count = 1;
    if (lua_gettop(L) >= 2 && !lua_isnoneornil(L, 2)) {
        count = int(luaL_checkinteger(L, 2));
    }
    if (count <= 0) { lua_pushinteger(L, 0); return 1; }
    ParticleSystemComponent* ps = FindParticleSystem(host, name);
    if (!ps) { lua_pushinteger(L, 0); return 1; }
    Entity* e = host->BoundScene()->FindByName(name);
    TransformComponent* tr = e ? e->GetComponent<TransformComponent>()
                                : nullptr;
    if (!tr) { lua_pushinteger(L, 0); return 1; }
    // Lazy-resize the pool so emit-before-the-first-Tick still
    // works. The Tick path uses the same idiom.
    if (ps->maxParticles < 1) ps->maxParticles = 1;
    if (int(ps->_pool.size()) != ps->maxParticles) {
        ps->_pool.assign(size_t(ps->maxParticles),
            ParticleSystemComponent::Particle{});
        ps->_liveCount = 0;
    }
    // Seed lazily the same way Tick does so two adjacent
    // particle.emit calls on a brand-new component don't
    // emit identical sequences.
    if (ps->_rng == 0) ps->_rng = 0x9E3779B9u + 1u;
    auto xs = [](std::uint32_t& s) -> std::uint32_t {
        if (s == 0) s = 0x9E3779B9u;
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    };
    auto frand = [&](std::uint32_t& s, float lo, float hi) {
        const std::uint32_t r = xs(s);
        const float u = float(r) * (1.0f / 4294967296.0f);
        return lo + (hi - lo) * u;
    };
    int emitted = 0;
    while (emitted < count &&
           ps->_liveCount < ps->maxParticles) {
        auto& p = ps->_pool[size_t(ps->_liveCount++)];
        ++ps->_emittedTotal;
        ++emitted;
        p.pos = { tr->position.x, tr->position.y };
        const float ang = frand(ps->_rng,
            ps->dirAngleMinDeg, ps->dirAngleMaxDeg) *
            (3.14159265358979323846f / 180.0f);
        const float spd = frand(ps->_rng,
            ps->startSpeedMin, ps->startSpeedMax);
        p.vel = { std::cos(ang) * spd,
                  std::sin(ang) * spd };
        p.age      = 0.0f;
        p.lifetime = frand(ps->_rng,
            ps->lifetimeMin,
            std::max(ps->lifetimeMin, ps->lifetimeMax));
        p.size     = frand(ps->_rng,
            ps->startSizeMin, ps->startSizeMax);
    }
    lua_pushinteger(L, emitted);
    return 1;
}

// particle.clear(entity) -> bool. Wipes the live pool without
// touching emission settings. Useful when an explosion finished
// + the next state shouldn't carry over residual smoke.
static int LuaParticleClear(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    ParticleSystemComponent* ps = FindParticleSystem(host, name);
    if (!ps) { lua_pushboolean(L, 0); return 1; }
    ps->_liveCount       = 0;
    ps->_emitAccum       = 0.0f;
    ps->_emittedTotal    = 0;
    ps->_elapsed         = 0.0f;
    ps->_burstNextIndex  = 0;
    lua_pushboolean(L, 1);
    return 1;
}

// particle.set_emission_rate(entity, rate) -> bool. Live tune
// the per-second rate. 0 disables continuous emission while
// leaving particle.emit() bursts untouched.
static int LuaParticleSetEmissionRate(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    const float rate = float(luaL_checknumber(L, 2));
    ParticleSystemComponent* ps = FindParticleSystem(host, name);
    if (!ps) { lua_pushboolean(L, 0); return 1; }
    ps->emissionRate = (rate < 0.0f) ? 0.0f : rate;
    lua_pushboolean(L, 1);
    return 1;
}

// particle.get_count(entity) -> int. Live particle count;
// useful for pacing the next burst or detecting "finished".
static int LuaParticleGetCount(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    ParticleSystemComponent* ps = FindParticleSystem(host, name);
    lua_pushinteger(L, ps ? ps->_liveCount : 0);
    return 1;
}

// particle.set_playing(entity, bool) -> bool. Toggles the
// auto-emit + integrate path. Setting to false freezes new
// emissions; setting back to true (without resetting) picks
// up where the emitter left off. particle.clear is the
// "wipe to zero" sibling.
static int LuaParticleSetPlaying(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    const bool on    = (lua_toboolean(L, 2) != 0);
    ParticleSystemComponent* ps = FindParticleSystem(host, name);
    if (!ps) { lua_pushboolean(L, 0); return 1; }
    // _started gates the rising-edge auto-play in Tick. Flip
    // it directly so the runtime doesn't fire playOnStart
    // again when we toggle back on.
    ps->_started    = on;
    ps->playOnStart = on;
    lua_pushboolean(L, 1);
    return 1;
}

// particle.is_playing(entity) -> bool. True when the
// component's _started flag is set + playOnStart says emission
// should continue. Mirrors the auto-emit gate the Tick uses.
static int LuaParticleIsPlaying(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    ParticleSystemComponent* ps = FindParticleSystem(host, name);
    lua_pushboolean(L,
        (ps && ps->_started && ps->playOnStart) ? 1 : 0);
    return 1;
}

// M9c11 camera.* helpers.
static CameraComponent* FindCamera(ScriptHost* host,
                                    const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<CameraComponent>();
}

// camera.set_zoom(entity, zoom) -> bool. Sets the component's
// zoom in pixels per world unit. Negative / zero values clamp
// to 0.01 so a typo doesn't divide-by-zero the projection.
static int LuaCameraSetZoom(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    const float z    = float(luaL_checknumber(L, 2));
    CameraComponent* cam = FindCamera(host, name);
    if (!cam) { lua_pushboolean(L, 0); return 1; }
    cam->zoom = (z < 0.01f) ? 0.01f : z;
    lua_pushboolean(L, 1);
    return 1;
}

// camera.get_zoom(entity) -> num or nil when entity has no
// CameraComponent.
static int LuaCameraGetZoom(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    CameraComponent* cam = FindCamera(host, name);
    if (!cam) { lua_pushnil(L); return 1; }
    lua_pushnumber(L, cam->zoom);
    return 1;
}

// camera.set_priority(entity, priority) -> bool. Higher wins
// when multiple cameras coexist; the runtime re-resolves the
// active camera every frame, so script-driven swaps land
// immediately.
static int LuaCameraSetPriority(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    const int   p    = int(luaL_checkinteger(L, 2));
    CameraComponent* cam = FindCamera(host, name);
    if (!cam) { lua_pushboolean(L, 0); return 1; }
    cam->priority = p;
    lua_pushboolean(L, 1);
    return 1;
}

// camera.get_priority(entity) -> int or nil.
static int LuaCameraGetPriority(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    CameraComponent* cam = FindCamera(host, name);
    if (!cam) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, cam->priority);
    return 1;
}

// camera.screen_to_world(sx, sy) -> wx, wy. Converts a screen-space
// pixel (origin top-left, Y down -- ImGui/mouse convention) to a
// world-space point under the highest-priority enabled camera, using
// its Transform's local position (not a fully composed world
// position -- matches transform.get_position()'s own limitation) and
// zoom. nil camera (none enabled) falls back to origin + zoom 1.
// Formalizes the manual screenToWorld() every tutorial had to hand-
// write; only correct when the viewport fills the whole window (the
// standalone Player), same caveat as those tutorials document.
static int LuaCameraScreenToWorld(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    Scene* scene = host ? host->BoundScene() : nullptr;
    const float sx = float(luaL_checknumber(L, 1));
    const float sy = float(luaL_checknumber(L, 2));
    NaraGame::Vec3 camPos{0.0f, 0.0f, 0.0f};
    float zoom = 1.0f;
    if (scene) {
        Entity* best = nullptr;
        int bestPrio = 0;
        auto walk = [&](auto& self, const std::vector<EntityId>& roots) -> void {
            std::vector<EntityId> stack(roots.begin(), roots.end());
            while (!stack.empty()) {
                EntityId id = stack.back(); stack.pop_back();
                Entity* e = scene->Get(id);
                if (!e) continue;
                for (EntityId childId : e->children) stack.push_back(childId);
                if (!e->enabled) continue;
                auto* cam = e->GetComponent<CameraComponent>();
                if (!cam) continue;
                if (!best || cam->priority > bestPrio) {
                    best = e; bestPrio = cam->priority;
                }
            }
        };
        walk(walk, scene->Roots());
        if (best) {
            if (auto* t = best->GetComponent<TransformComponent>()) camPos = t->position;
            if (auto* cam = best->GetComponent<CameraComponent>()) zoom = std::max(0.01f, cam->zoom);
        }
    }
    const float w = float(NaraGame::Application::Get().GetWindow().Width());
    const float h = float(NaraGame::Application::Get().GetWindow().Height());
    const float wx = camPos.x + (sx - w * 0.5f) / zoom;
    const float wy = camPos.y - (sy - h * 0.5f) / zoom;
    lua_pushnumber(L, wx);
    lua_pushnumber(L, wy);
    return 2;
}

// camera.get_active() -> str entity name (or "" when no
// CameraComponent is enabled). Walks the scene + picks the
// highest-priority enabled CameraComponent; ties break in
// traversal order.
static int LuaCameraGetActive(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    Scene* scene = host ? host->BoundScene() : nullptr;
    if (!scene) { lua_pushstring(L, ""); return 1; }
    Entity*  best     = nullptr;
    int      bestPrio = 0;
    auto walk = [&](auto& self,
                    const std::vector<EntityId>& roots) -> void {
        std::vector<EntityId> stack(roots.begin(), roots.end());
        while (!stack.empty()) {
            EntityId id = stack.back(); stack.pop_back();
            Entity* e = scene->Get(id);
            if (!e) continue;
            for (EntityId childId : e->children) stack.push_back(childId);
            if (!e->enabled) continue;
            auto* cam = e->GetComponent<CameraComponent>();
            if (!cam) continue;
            if (!best || cam->priority > bestPrio) {
                best     = e;
                bestPrio = cam->priority;
            }
        }
    };
    walk(walk, scene->Roots());
    lua_pushstring(L, best ? best->name.c_str() : "");
    return 1;
}

// M9c16 Lua <-> MiniJson value bridge. Used by state.save +
// state.load to serialise the per-game `state` table. Handles
// nested tables (encoded as objects when keys are strings,
// arrays when keys are a contiguous 1..N integer range),
// numbers (float-or-int auto-detect), strings + booleans.
// Nil values are skipped on encode. Cycles are detected via a
// visited-set so a misconfigured state graph can't blow the
// stack.
static NaraGame::MiniJson::Value LuaToJson(
        lua_State* L, int idx,
        std::unordered_set<const void*>& visited) {
    using NaraGame::MiniJson::Value;
    const int absIdx = lua_absindex(L, idx);
    const int t = lua_type(L, absIdx);
    if (t == LUA_TBOOLEAN) {
        return Value::MakeBool(lua_toboolean(L, absIdx) != 0);
    }
    if (t == LUA_TNUMBER) {
        return Value::MakeNumber(double(lua_tonumber(L, absIdx)));
    }
    if (t == LUA_TSTRING) {
        size_t n = 0;
        const char* s = lua_tolstring(L, absIdx, &n);
        return Value::MakeString(std::string(s, n));
    }
    if (t != LUA_TTABLE) {
        // nil + everything else encode as nothing useful; the
        // table writer ignores nulls so a userdata field just
        // drops out of the save.
        Value v;  // default = Null
        return v;
    }
    const void* ptr = lua_topointer(L, absIdx);
    if (ptr && !visited.insert(ptr).second) {
        // Cycle -- write an empty object so the JSON stays
        // valid.
        return Value::MakeObject();
    }
    // Decide array vs object: scan once for integer keys.
    bool asArray = true;
    int  maxIdx  = 0;
    lua_pushnil(L);
    while (lua_next(L, absIdx) != 0) {
        if (lua_type(L, -2) != LUA_TNUMBER) {
            asArray = false;
        } else {
            const lua_Number k = lua_tonumber(L, -2);
            const int ki = int(k);
            if (lua_Number(ki) != k || ki < 1) {
                asArray = false;
            } else if (ki > maxIdx) {
                maxIdx = ki;
            }
        }
        lua_pop(L, 1);  // pop value, keep key
    }
    if (asArray) {
        Value arr = Value::MakeArray();
        for (int i = 1; i <= maxIdx; ++i) {
            lua_rawgeti(L, absIdx, i);
            arr.Push(LuaToJson(L, -1, visited));
            lua_pop(L, 1);
        }
        return arr;
    }
    Value obj = Value::MakeObject();
    lua_pushnil(L);
    while (lua_next(L, absIdx) != 0) {
        const int kt = lua_type(L, -2);
        std::string key;
        if (kt == LUA_TSTRING) {
            size_t n = 0;
            const char* s = lua_tolstring(L, -2, &n);
            key.assign(s, n);
        } else if (kt == LUA_TNUMBER) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%g",
                           lua_tonumber(L, -2));
            key = buf;
        } else {
            lua_pop(L, 1);
            continue;
        }
        obj.Add(key, LuaToJson(L, -1, visited));
        lua_pop(L, 1);
    }
    return obj;
}

static void JsonToLua(lua_State* L,
                       const NaraGame::MiniJson::Value& v) {
    using NaraGame::MiniJson::Value;
    if (v.IsNull())   { lua_pushnil(L); return; }
    if (v.IsBool())   { lua_pushboolean(L, v.boolValue ? 1 : 0); return; }
    if (v.IsNumber()) { lua_pushnumber(L, v.numberValue); return; }
    if (v.IsString()) {
        lua_pushlstring(L, v.stringValue.data(),
                         v.stringValue.size());
        return;
    }
    if (v.IsArray()) {
        lua_createtable(L, int(v.arrayValue.size()), 0);
        for (size_t i = 0; i < v.arrayValue.size(); ++i) {
            JsonToLua(L, v.arrayValue[i]);
            lua_rawseti(L, -2, int(i + 1));
        }
        return;
    }
    if (v.IsObject()) {
        lua_createtable(L, 0, 8);
        // MiniJson stores objects via internal arrays whose
        // contents we walk here. The header file exposes a
        // sister field name we can't lean on portably, so we
        // iterate the public Find-equivalent surface by
        // collecting keys via the parser's own iteration on
        // demand. For our save scope, the object writer above
        // also produced parallel objectKeys / objectValues
        // vectors, which we read directly below.
        const auto& keys = v.objectKeys;
        const auto& vals = v.objectValues;
        const size_t n = keys.size() < vals.size()
                          ? keys.size() : vals.size();
        for (size_t i = 0; i < n; ++i) {
            lua_pushlstring(L, keys[i].data(), keys[i].size());
            JsonToLua(L, vals[i]);
            lua_settable(L, -3);
        }
        return;
    }
    lua_pushnil(L);
}

static std::string SaveDir() {
    return "saves";
}

static std::string SafeSlot(const char* slot) {
    if (!slot || !*slot) return "default";
    std::string s = slot;
    for (char& c : s) {
        if (!((c >= 'a' && c <= 'z') ||
              (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') ||
               c == '_' || c == '-')) {
            c = '_';
        }
    }
    return s;
}

static std::string SlotPath(const char* slot) {
    return SaveDir() + "/" + SafeSlot(slot) + ".json";
}

// state.save(slot?) -> bool. Walks the global `state` table
// + writes it to saves/<slot>.json. `slot` defaults to
// "default"; safe-chars only ([A-Za-z0-9_-]), anything else
// becomes '_' so a script can't escape the saves/ directory.
static int LuaStateSave(lua_State* L) {
    const char* slot = lua_gettop(L) >= 1
        ? luaL_checkstring(L, 1) : "default";
    lua_getglobal(L, "state");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 0);
        return 1;
    }
    std::unordered_set<const void*> visited;
    NaraGame::MiniJson::Value v = LuaToJson(L, -1, visited);
    lua_pop(L, 1);
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(SaveDir(), ec);
    std::ofstream out(SlotPath(slot), std::ios::binary);
    if (!out) { lua_pushboolean(L, 0); return 1; }
    out << NaraGame::MiniJson::Write(v);
    lua_pushboolean(L, out.good() ? 1 : 0);
    return 1;
}

// state.load(slot?) -> bool. Replaces the global `state`
// table with the parsed JSON contents. Missing slot file +
// invalid JSON return false + leave the existing `state`
// untouched so a corrupted save can't wipe the live session.
static int LuaStateLoad(lua_State* L) {
    const char* slot = lua_gettop(L) >= 1
        ? luaL_checkstring(L, 1) : "default";
    std::ifstream in(SlotPath(slot), std::ios::binary);
    if (!in) { lua_pushboolean(L, 0); return 1; }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string src = ss.str();
    std::string err;
    const NaraGame::MiniJson::Value v =
        NaraGame::MiniJson::Parse(src, &err);
    if (!err.empty()) {
        lua_pushboolean(L, 0); return 1;
    }
    JsonToLua(L, v);
    lua_setglobal(L, "state");
    lua_pushboolean(L, 1);
    return 1;
}

// state.clear() -> nil. Resets the global `state` table to
// empty without touching the on-disk slots.
static int LuaStateClear(lua_State* L) {
    lua_newtable(L);
    lua_setglobal(L, "state");
    return 0;
}

// state.exists(slot?) -> bool. Cheap probe so UI code can
// gate a "Continue" button without trying to parse the file.
static int LuaStateExists(lua_State* L) {
    const char* slot = lua_gettop(L) >= 1
        ? luaL_checkstring(L, 1) : "default";
    namespace fs = std::filesystem;
    std::error_code ec;
    lua_pushboolean(L,
        fs::exists(SlotPath(slot), ec) ? 1 : 0);
    return 1;
}

// state.delete_slot(slot?) -> bool. Removes one slot file
// from disk. The in-memory `state` table is untouched -- call
// state.clear separately if the caller wants a fresh start.
static int LuaStateDeleteSlot(lua_State* L) {
    const char* slot = lua_gettop(L) >= 1
        ? luaL_checkstring(L, 1) : "default";
    namespace fs = std::filesystem;
    std::error_code ec;
    const bool ok = fs::remove(SlotPath(slot), ec);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

// M9c15 scene.load(path_or_guid) -> bool. Queues a scene
// swap; the host actually executes it at the end of the
// current frame so the script callback iterating live
// entities doesn't see them disappear mid-loop. Path rule:
// absolute paths are used verbatim; every relative path is
// anchored to the project via AssetDatabase's AssetsRoot()
// (<project>/Assets). A leading "Assets/" is treated as the
// project-relative spelling ("Assets/Scenes/L1.nscene" ->
// <project>/Assets/Scenes/L1.nscene) rather than left to
// resolve against the process working directory, which is
// wherever the editor happened to be launched from.
static int LuaSceneLoad(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host) { lua_pushboolean(L, 0); return 1; }
    const char* arg = luaL_checkstring(L, 1);
    if (!arg || !*arg) { lua_pushboolean(L, 0); return 1; }
    std::string resolved = arg;
    const bool isAbs =
        (resolved.size() >= 2 && resolved[1] == ':') ||
        (!resolved.empty() && (resolved[0] == '/' ||
                                resolved[0] == '\\'));
    if (!isAbs && host->BoundAssetDatabase()) {
        const std::string& root =
            host->BoundAssetDatabase()->AssetsRoot();
        if (!root.empty()) {
            std::string rel = std::move(resolved);
            if (rel.compare(0, 7, "Assets/") == 0 ||
                rel.compare(0, 7, "Assets\\") == 0) {
                rel.erase(0, 7);
            }
            std::string joined = root;
            if (joined.back() != '/' && joined.back() != '\\') {
                joined.push_back('/');
            }
            joined.append(rel);
            resolved = std::move(joined);
        }
    }
    host->SetPendingSceneLoad(resolved);
    // M10c3 optional transition table. Shape:
    //   scene.load(path, {fade_out=0.5, fade_in=0.5,
    //                      color={r=0,g=0,b=0}})
    // Missing keys default to 0 / black. `fade_out` covers the
    // outgoing scene before swap; `fade_in` reveals the new one
    // after. A solid `color` rect is alpha-blended on top of the
    // viewport while the timer runs.
    if (lua_gettop(L) >= 2 && lua_istable(L, 2)) {
        float fadeOut = 0.0f, fadeIn = 0.0f;
        float r = 0.0f, g = 0.0f, b = 0.0f;
        lua_getfield(L, 2, "fade_out");
        if (lua_isnumber(L, -1)) fadeOut = float(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "fade_in");
        if (lua_isnumber(L, -1)) fadeIn  = float(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, 2, "color");
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, "r");
            if (lua_isnumber(L, -1)) r = float(lua_tonumber(L, -1));
            lua_pop(L, 1);
            lua_getfield(L, -1, "g");
            if (lua_isnumber(L, -1)) g = float(lua_tonumber(L, -1));
            lua_pop(L, 1);
            lua_getfield(L, -1, "b");
            if (lua_isnumber(L, -1)) b = float(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (fadeOut < 0.0f) fadeOut = 0.0f;
        if (fadeIn  < 0.0f) fadeIn  = 0.0f;
        host->SetPendingTransition(fadeOut, fadeIn, r, g, b);
    }
    lua_pushboolean(L, 1);
    return 1;
}

// scene.overlap_circle(cx, cy, r) -> table of entity names.
// Same area-query shape as overlap_box but with a virtual
// circle. Box colliders use the nearest-point-on-box clamp,
// circle colliders use centre distance vs summed radii.
static int LuaSceneOverlapCircle(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_newtable(L);
    if (!host || !host->BoundScene()) return 1;
    const float cx = float(luaL_checknumber(L, 1));
    const float cy = float(luaL_checknumber(L, 2));
    const float r  = float(luaL_checknumber(L, 3));
    const float r2 = r * r;
    Scene* scene = host->BoundScene();
    int idx = 1;
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        for (EntityId childId : e->children) stack.push_back(childId);
        if (!e->enabled) continue;
        auto* tr = e->GetComponent<TransformComponent>();
        if (!tr) continue;
        auto* bc = e->GetComponent<BoxColliderComponent>();
        auto* cc = e->GetComponent<CircleColliderComponent>();
        if (!bc && !cc) continue;
        bool hit = false;
        if (bc) {
            const float halfX = bc->size.x * 0.5f * tr->scale.x;
            const float halfY = bc->size.y * 0.5f * tr->scale.y;
            const float ex = tr->position.x + bc->offset.x;
            const float ey = tr->position.y + bc->offset.y;
            const float rotRad = tr->rotation
                * 3.14159265358979323846f / 180.0f;
            const float cosR = std::cos(rotRad);
            const float sinR = std::sin(rotRad);
            // Rotate the world-space query-circle centre into the
            // box's local frame, then run the regular axis-
            // aligned clamp + radius compare.
            const float relX = cx - ex;
            const float relY = cy - ey;
            const float lx =  cosR * relX + sinR * relY;
            const float ly = -sinR * relX + cosR * relY;
            const float qx = std::clamp(lx, -halfX, halfX);
            const float qy = std::clamp(ly, -halfY, halfY);
            const float ddx = lx - qx;
            const float ddy = ly - qy;
            hit = (ddx * ddx + ddy * ddy) <= r2;
        } else {
            const float scaleAvg =
                (tr->scale.x + tr->scale.y) * 0.5f;
            const float ex = tr->position.x + cc->offset.x;
            const float ey = tr->position.y + cc->offset.y;
            const float er = cc->radius * scaleAvg;
            const float ddx = cx - ex;
            const float ddy = cy - ey;
            const float sum = r + er;
            hit = (ddx * ddx + ddy * ddy) <= sum * sum;
        }
        if (hit) {
            lua_pushstring(L, e->name.c_str());
            lua_rawseti(L, -2, idx++);
        }
    }
    return 1;
}

// scene.find_by_component(type_name) -> table of strings. DFS
// walks the entity graph + returns every entity whose
// components vector contains an entry whose TypeName() matches.
// Lets scripts iterate "every entity with an Animator" /
// "every Tilemap" / "every Script" without keeping a manual
// registry in Lua. Returns an empty table for unknown types or
// when nothing matches.
static int LuaSceneFindByComponent(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_newtable(L);
    if (!host || !host->BoundScene()) return 1;
    const char* typeName = luaL_checkstring(L, 1);
    Scene* scene = host->BoundScene();
    int idx = 1;
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        for (EntityId childId : e->children) stack.push_back(childId);
        for (const auto& c : e->components) {
            if (c && std::strcmp(c->TypeName(), typeName) == 0) {
                lua_pushstring(L, e->name.c_str());
                lua_rawseti(L, -2, idx++);
                break;
            }
        }
    }
    return 1;
}

// scene.entity_at(x, y) -> string. Walks every enabled entity
// that carries a SpriteRenderer + tests its world-space AABB
// against the (x, y) point. Returns the topmost hit by
// orderInLayer (with simple sortingLayer-string equality as a
// tie-breaker fence) or the empty string when nothing is under
// the point. Useful for mouse-picking in Lua-driven editor
// tooling + click-to-select gameplay logic.
static int LuaSceneEntityAt(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushstring(L, ""); return 1;
    }
    const float wx = float(luaL_checknumber(L, 1));
    const float wy = float(luaL_checknumber(L, 2));
    Scene* scene = host->BoundScene();
    // Pick: keep the entity with the highest orderInLayer among
    // hits; the empty pick stays "no entity".
    const Entity* best = nullptr;
    int bestOrder = 0;
    // Walk every entity via the same DFS the other helpers use.
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        for (EntityId childId : e->children) stack.push_back(childId);
        if (!e->enabled) continue;
        auto* tr = e->GetComponent<TransformComponent>();
        auto* sp = e->GetComponent<SpriteRendererComponent>();
        if (!tr || !sp) continue;
        // M7c15: world point routed into the sprite's local
        // frame so the pick honours Transform.rotation. Z is
        // ignored because the editor is 2D-first.
        const float halfX =
            sp->size.x * 0.5f * tr->scale.x;
        const float halfY =
            sp->size.y * 0.5f * tr->scale.y;
        const float relX = wx - tr->position.x;
        const float relY = wy - tr->position.y;
        const float rotRad = tr->rotation
            * 3.14159265358979323846f / 180.0f;
        const float cosR = std::cos(rotRad);
        const float sinR = std::sin(rotRad);
        const float lx =  cosR * relX + sinR * relY;
        const float ly = -sinR * relX + cosR * relY;
        if (std::fabs(lx) > halfX || std::fabs(ly) > halfY)
            continue;
        if (!best || sp->orderInLayer >= bestOrder) {
            best = e;
            bestOrder = sp->orderInLayer;
        }
    }
    lua_pushstring(L, best ? best->name.c_str() : "");
    return 1;
}

// scene.destroy_self. Fires from inside a lifecycle hook +
// destroys whichever entity the host is currently dispatching
// to. Outside a dispatch the call is a silent no-op so a stray
// `scene.destroy_self()` from top-level code can't wipe the
// scene. Re-uses FireScriptDestroyTree so children + OnDestroy
// notifications follow the same path scene.destroy_entity does.
static int LuaSceneDestroySelf(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    const std::string& name = host->DispatchEntity();
    if (name.empty()) { lua_pushboolean(L, 0); return 1; }
    Scene* scene = host->BoundScene();
    Entity* e = scene->FindByName(name);
    if (!e) { lua_pushboolean(L, 0); return 1; }
    const EntityId id = e->id;
    FireScriptDestroyTree(host, scene, id);
    scene->DestroyEntity(id);
    lua_pushboolean(L, 1);
    return 1;
}

// scene.parent_of / children_of / set_parent. Lets scripts walk
// the entity hierarchy + reparent at runtime. parent_of returns
// the parent's name string (empty string when the entity is a
// root or missing); children_of returns a 1-indexed table of
// child names. set_parent wraps Scene::Reparent + understands an
// empty parent argument as "make this entity a root".
static int LuaSceneParentOf(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushstring(L, ""); return 1;
    }
    Scene* scene = host->BoundScene();
    Entity* e = scene->FindByName(luaL_checkstring(L, 1));
    if (!e || e->parent == kInvalidEntityId) {
        lua_pushstring(L, ""); return 1;
    }
    Entity* p = scene->Get(e->parent);
    lua_pushstring(L, p ? p->name.c_str() : "");
    return 1;
}
static int LuaSceneChildrenOf(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_newtable(L);
    if (!host || !host->BoundScene()) return 1;
    Scene* scene = host->BoundScene();
    Entity* e = scene->FindByName(luaL_checkstring(L, 1));
    if (!e) return 1;
    int idx = 1;
    for (EntityId childId : e->children) {
        Entity* c = scene->Get(childId);
        if (!c) continue;
        lua_pushstring(L, c->name.c_str());
        lua_rawseti(L, -2, idx++);
    }
    return 1;
}
static int LuaSceneSetParent(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    Scene* scene = host->BoundScene();
    Entity* e = scene->FindByName(luaL_checkstring(L, 1));
    if (!e) { lua_pushboolean(L, 0); return 1; }
    const char* parentName = luaL_optstring(L, 2, nullptr);
    EntityId newParent = kInvalidEntityId;
    if (parentName && parentName[0] != '\0') {
        // Missing parent name is a typo, not a "make me root"
        // signal -- callers that want a root should pass "" or
        // nil explicitly. Distinguish by returning false here.
        Entity* p = scene->FindByName(parentName);
        if (!p) { lua_pushboolean(L, 0); return 1; }
        newParent = p->id;
    }
    scene->Reparent(e->id, newParent);
    lua_pushboolean(L, 1);
    return 1;
}

// scene.set_enabled / is_enabled. Flipping enabled triggers the
// M6c17 OnEnable / OnDisable edge detection on the next
// TickScripts pass, so a script that toggles its own host
// observes the lifecycle hooks fire as a side-effect.
static int LuaSceneSetEnabled(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    Entity* e = host->BoundScene()->FindByName(
        luaL_checkstring(L, 1));
    if (!e) { lua_pushboolean(L, 0); return 1; }
    e->enabled = lua_toboolean(L, 2) != 0;
    lua_pushboolean(L, 1);
    return 1;
}
static int LuaSceneIsEnabled(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    Entity* e = host->BoundScene()->FindByName(
        luaL_checkstring(L, 1));
    lua_pushboolean(L, e && e->enabled);
    return 1;
}

// scene.add_component / has_component / remove_component. Each
// callback resolves the entity by name through BoundScene and
// returns `false` (silent no-op) when the lookup fails so scripts
// can probe for the right entity without raising errors.
static int LuaSceneAddComponent(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    const char* entityName = luaL_checkstring(L, 1);
    const char* typeName   = luaL_checkstring(L, 2);
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) { lua_pushboolean(L, 0); return 1; }
    auto& reg = ComponentRegistry::Get();
    auto comp = reg.Create(typeName);
    if (!comp) { lua_pushboolean(L, 0); return 1; }
    e->components.push_back(std::move(comp));
    lua_pushboolean(L, 1);
    return 1;
}
static int LuaSceneHasComponent(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    const char* entityName = luaL_checkstring(L, 1);
    const char* typeName   = luaL_checkstring(L, 2);
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) { lua_pushboolean(L, 0); return 1; }
    for (const auto& c : e->components) {
        if (c && std::strcmp(c->TypeName(), typeName) == 0) {
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}
static int LuaSceneRemoveComponent(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    if (!host || !host->BoundScene()) {
        lua_pushboolean(L, 0); return 1;
    }
    const char* entityName = luaL_checkstring(L, 1);
    const char* typeName   = luaL_checkstring(L, 2);
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) { lua_pushboolean(L, 0); return 1; }
    // Erase the first matching component. Multiple components of
    // the same type are unusual but allowed in the data model;
    // a subsequent remove call clears the next slot.
    for (size_t i = 0; i < e->components.size(); ++i) {
        const auto& c = e->components[i];
        if (c && std::strcmp(c->TypeName(), typeName) == 0) {
            e->components.erase(e->components.begin() + i);
            lua_pushboolean(L, 1);
            return 1;
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

static int LuaSceneAllEntities(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    Scene* scene = host ? host->BoundScene() : nullptr;
    lua_newtable(L);
    if (!scene) return 1;
    int idx = 1;
    std::vector<EntityId> stack(scene->Roots().begin(),
                                scene->Roots().end());
    while (!stack.empty()) {
        EntityId id = stack.back(); stack.pop_back();
        Entity* e = scene->Get(id);
        if (!e) continue;
        lua_pushstring(L, e->name.c_str());
        lua_rawseti(L, -2, idx++);
        for (EntityId childId : e->children) stack.push_back(childId);
    }
    return 1;
}

// time.delta / time.elapsed / time.frame_count / time.fps.
// delta() + fps() route through ImGui's own per-frame stats
// (ImGui already maintains a smoothed Framerate alongside the
// raw DeltaTime); elapsed() + frame_count() come from the host's
// own running totals (Tick(dt) bumps them once per editor frame).
static int LuaTimeDelta(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_pushnumber(L, host ? host->DeltaTime() : 0.0f);
    return 1;
}
static int LuaTimeElapsed(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_pushnumber(L, host ? host->Elapsed() : 0.0);
    return 1;
}
static int LuaTimeFrameCount(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    lua_pushinteger(L,
        host ? lua_Integer(host->FrameCount()) : lua_Integer(0));
    return 1;
}
static int LuaTimeFps(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const float dt = host ? host->DeltaTime() : 0.0f;
    lua_pushnumber(L, dt > 0.0f ? 1.0f / dt : 0.0f);
    return 1;
}

// app.quit() -> nil. Requests a clean shutdown after the current Lua
// callback returns; Application::Run exits its loop and executes OnStop.
static int LuaAppQuit(lua_State* L) {
    (void)L;
    NaraGame::Application::Get().Close();
    return 0;
}

static int LuaScreenSetResolution(lua_State* L) {
    const int width = std::max(320, int(luaL_checkinteger(L, 1)));
    const int height = std::max(180, int(luaL_checkinteger(L, 2)));
    const bool fullscreen = lua_gettop(L) >= 3 && lua_toboolean(L, 3);
    auto& window = NaraGame::Application::Get().GetWindow();
    window.SetFullscreen(fullscreen);
    if (!fullscreen) window.SetSize(uint32_t(width), uint32_t(height));
    return 0;
}
static int LuaScreenWidth(lua_State* L) {
    lua_pushinteger(L, NaraGame::Application::Get().GetWindow().Width()); return 1;
}
static int LuaScreenHeight(lua_State* L) {
    lua_pushinteger(L, NaraGame::Application::Get().GetWindow().Height()); return 1;
}
static int LuaScreenFullscreen(lua_State* L) {
    lua_pushboolean(L, NaraGame::Application::Get().GetWindow().IsFullscreen()); return 1;
}
static int LuaScreenSetMode(lua_State* L) {
    const char* mode = luaL_checkstring(L, 1);
    if (std::strcmp(mode, "fullscreen") == 0) {
        NaraGame::Application::Get().GetWindow().SetFullscreen(true);
    } else if (std::strcmp(mode, "windowed") == 0) {
        NaraGame::Application::Get().GetWindow().SetFullscreen(false);
    } else {
        return luaL_error(L, "screen.set_mode expects 'windowed' or 'fullscreen'");
    }
    return 0;
}
static int LuaScreenMode(lua_State* L) {
    lua_pushstring(L, NaraGame::Application::Get().GetWindow().IsFullscreen()
                          ? "fullscreen" : "windowed");
    return 1;
}

// Same pattern again for SpriteRendererComponent. Entities without
// a renderer are common (light-only / logic-only entities) so the
// nullptr return is the expected "silent no-op" path.
static SpriteRendererComponent* FindSpriteRenderer(
        ScriptHost* host, const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<SpriteRendererComponent>();
}

// Same pattern for TextComponent.
static TextComponent* FindText(ScriptHost* host, const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<TextComponent>();
}

// text.set_string / get_string / set_color -- the minimal runtime
// surface for the Text component (HUD labels, score counters, etc.
// that need to change at runtime; font/glyph layout stay editor-side,
// same split as sprite.* leaving GUID swaps to the inspector).
static int LuaTextSetString(lua_State* L) {
    auto* t = FindText(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) return 0;
    t->text = luaL_checkstring(L, 2);
    return 0;
}
static int LuaTextGetString(lua_State* L) {
    auto* t = FindText(HostFromUpvalue(L), luaL_checkstring(L, 1));
    lua_pushstring(L, t ? t->text.c_str() : "");
    return 1;
}
static int LuaTextSetColor(lua_State* L) {
    auto* t = FindText(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) return 0;
    t->color = NaraGame::Color{
        float(luaL_checknumber(L, 2)),
        float(luaL_checknumber(L, 3)),
        float(luaL_checknumber(L, 4)),
        float(luaL_checknumber(L, 5))};
    return 0;
}
static int LuaTextGetColor(lua_State* L) {
    auto* t = FindText(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) {
        lua_pushnumber(L, 1); lua_pushnumber(L, 1);
        lua_pushnumber(L, 1); lua_pushnumber(L, 1);
        return 4;
    }
    lua_pushnumber(L, t->color.r);
    lua_pushnumber(L, t->color.g);
    lua_pushnumber(L, t->color.b);
    lua_pushnumber(L, t->color.a);
    return 4;
}

// Same pattern for TilemapComponent.
static TilemapComponent* FindTilemap(ScriptHost* host, const char* entityName) {
    if (!host || !host->BoundScene() || !entityName) return nullptr;
    Entity* e = host->BoundScene()->FindByName(entityName);
    if (!e) return nullptr;
    return e->GetComponent<TilemapComponent>();
}

// tilemap.get_tile/set_tile/clear_tile/has_tile -- runtime editing of
// a Tilemap's sparse cell grid (break a block, grow a bridge, swap a
// door cell for a floor cell, ...). `cells` is read fresh every frame
// by both the Editor preview and the Player's render + collision
// passes (OnRender()/ResolveCollisions() re-walk it each call), so a
// script writing here takes effect on the very next frame with no
// extra invalidation step.
static int LuaTilemapGetTile(lua_State* L) {
    auto* tm = FindTilemap(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!tm) { lua_pushnil(L); return 1; }
    const int gx = int(luaL_checkinteger(L, 2));
    const int gy = int(luaL_checkinteger(L, 3));
    auto it = tm->cells.find({gx, gy});
    if (it == tm->cells.end()) { lua_pushnil(L); return 1; }
    lua_pushinteger(L, it->second);
    return 1;
}
static int LuaTilemapSetTile(lua_State* L) {
    auto* tm = FindTilemap(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!tm) return 0;
    const int gx = int(luaL_checkinteger(L, 2));
    const int gy = int(luaL_checkinteger(L, 3));
    const int index = int(luaL_checkinteger(L, 4));
    tm->cells[{gx, gy}] = index;
    return 0;
}
static int LuaTilemapClearTile(lua_State* L) {
    auto* tm = FindTilemap(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!tm) return 0;
    const int gx = int(luaL_checkinteger(L, 2));
    const int gy = int(luaL_checkinteger(L, 3));
    tm->cells.erase({gx, gy});
    return 0;
}
static int LuaTilemapHasTile(lua_State* L) {
    auto* tm = FindTilemap(HostFromUpvalue(L), luaL_checkstring(L, 1));
    lua_pushboolean(L, tm && tm->cells.count({
        int(luaL_checkinteger(L, 2)), int(luaL_checkinteger(L, 3))}) != 0);
    return 1;
}

// tilemap.world_to_cell(entityName, wx, wy) -> gx, gy (or nil if the
// entity has no Tilemap/Transform, or its cell size resolves to
// zero). Resolves cell size the same way DrawTilemap() in the Player
// does: prefer the Tileset asset's cellPixelW/H + its texture's
// pixelsPerUnit, falling back to the component's own cellPixelW/H
// against its own `tileset` GUID when it points straight at a texture
// instead of a .ntileset asset. Rotation is ignored, same
// simplification scene.find_path's cell-space already makes for
// rotated tilemaps -- callers rotating terrain should account for it
// themselves.
static int LuaTilemapWorldToCell(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    const char* name = luaL_checkstring(L, 1);
    auto* tm = FindTilemap(host, name);
    Entity* e = host && host->BoundScene() ? host->BoundScene()->FindByName(name) : nullptr;
    auto* tr = e ? e->GetComponent<TransformComponent>() : nullptr;
    if (!tm || !tr) { lua_pushnil(L); return 1; }
    const float wx = float(luaL_checknumber(L, 2));
    const float wy = float(luaL_checknumber(L, 3));
    AssetDatabase* db = host->BoundAssetDatabase();
    AssetGuid textureGuid = tm->tileset;
    float cellW = float(tm->cellPixelW);
    float cellH = float(tm->cellPixelH);
    if (db) {
        if (TilesetAsset* ts = db->GetTileset(tm->tileset)) {
            textureGuid = ts->texture;
            cellW = float(ts->cellPixelW);
            cellH = float(ts->cellPixelH);
        }
        if (const auto* texEntry = db->FindByGuid(textureGuid)) {
            TextureImportSettings imp;
            imp.FromJson(texEntry->importSettings);
            if (imp.pixelsPerUnit > 0.0f) {
                cellW /= imp.pixelsPerUnit;
                cellH /= imp.pixelsPerUnit;
            }
        }
    }
    cellW *= tr->scale.x;
    cellH *= tr->scale.y;
    if (std::abs(cellW) < 1e-6f || std::abs(cellH) < 1e-6f) {
        lua_pushnil(L);
        return 1;
    }
    const int gx = int(std::floor((wx - tr->position.x) / cellW));
    const int gy = int(std::floor((wy - tr->position.y) / cellH));
    lua_pushinteger(L, gx);
    lua_pushinteger(L, gy);
    return 2;
}

// sprite.set_color / get_color / set_alpha / get_alpha /
// set_sub_sprite / get_sub_sprite / set_flip_x / get_flip_x /
// set_flip_y / get_flip_y / set_size / get_size / set_order /
// get_order. Sprite GUID swaps + drawMode + sortingLayer stay
// editor-side for now -- the inspector handles those cleanly and
// runtime scripts rarely need to touch them.
static int LuaSpriteSetColor(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->color = NaraGame::Color{
        float(luaL_checknumber(L, 2)),
        float(luaL_checknumber(L, 3)),
        float(luaL_checknumber(L, 4)),
        float(luaL_checknumber(L, 5))};
    return 0;
}
static int LuaSpriteGetColor(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) {
        lua_pushnumber(L, 1); lua_pushnumber(L, 1);
        lua_pushnumber(L, 1); lua_pushnumber(L, 1);
        return 4;
    }
    lua_pushnumber(L, s->color.r);
    lua_pushnumber(L, s->color.g);
    lua_pushnumber(L, s->color.b);
    lua_pushnumber(L, s->color.a);
    return 4;
}
// Convenience getters / setters for the alpha channel -- the
// "fade in / fade out" pattern doesn't need to round-trip rgb.
static int LuaSpriteSetAlpha(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->color.a = float(luaL_checknumber(L, 2));
    return 0;
}
static int LuaSpriteGetAlpha(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    lua_pushnumber(L, s ? s->color.a : 1.0f);
    return 1;
}
static int LuaSpriteSetSubSprite(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->subSprite = luaL_checkstring(L, 2);
    return 0;
}
static int LuaSpriteGetSubSprite(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    lua_pushstring(L, s ? s->subSprite.c_str() : "");
    return 1;
}
static int LuaSpriteSetFlipX(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->flipX = lua_toboolean(L, 2) != 0;
    return 0;
}
static int LuaSpriteGetFlipX(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    lua_pushboolean(L, s && s->flipX);
    return 1;
}
static int LuaSpriteSetFlipY(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->flipY = lua_toboolean(L, 2) != 0;
    return 0;
}
static int LuaSpriteGetFlipY(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    lua_pushboolean(L, s && s->flipY);
    return 1;
}
static int LuaSpriteSetSize(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->size.x = float(luaL_checknumber(L, 2));
    s->size.y = float(luaL_checknumber(L, 3));
    return 0;
}
static int LuaSpriteGetSize(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) { lua_pushnumber(L, 1); lua_pushnumber(L, 1); return 2; }
    lua_pushnumber(L, s->size.x);
    lua_pushnumber(L, s->size.y);
    return 2;
}
// sprite.set_quad(name, tlx,tly, trx,try, brx,bry, blx,bly) enables an
// arbitrary local-space quad. sprite.reset_quad restores the regular sprite
// rectangle. This lets Lua build pseudo-3D road strips without allocating
// geometry or reaching into the renderer.
static int LuaSpriteSetQuad(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!s) return 0;
    s->quadTL = {float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3))};
    s->quadTR = {float(luaL_checknumber(L, 4)), float(luaL_checknumber(L, 5))};
    s->quadBR = {float(luaL_checknumber(L, 6)), float(luaL_checknumber(L, 7))};
    s->quadBL = {float(luaL_checknumber(L, 8)), float(luaL_checknumber(L, 9))};
    s->customQuad = true;
    return 0;
}
static int LuaSpriteResetQuad(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (s) s->customQuad = false;
    return 0;
}
static int LuaSpriteSetUVRect(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!s) return 0;
    s->uvRect = {float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)),
                 float(luaL_checknumber(L, 4)), float(luaL_checknumber(L, 5))};
    return 0;
}
static int LuaSpriteSetOrder(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    if (!s) return 0;
    s->orderInLayer = int(luaL_checkinteger(L, 2));
    return 0;
}
static int LuaSpriteGetOrder(lua_State* L) {
    auto* s = FindSpriteRenderer(HostFromUpvalue(L),
                                  luaL_checkstring(L, 1));
    lua_pushinteger(L, s ? s->orderInLayer : 0);
    return 1;
}

// transform.set_position / get_position / set_rotation /
// get_rotation / set_scale / get_scale / translate. Mirrors the
// animator API shape: setters return nothing; vector getters
// return component values in stack order; missing entities +
// missing TransformComponents are silent no-ops.
static int LuaTransformSetPosition(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) return 0;
    t->position = NaraGame::Vec3{
        float(luaL_checknumber(L, 2)),
        float(luaL_checknumber(L, 3)),
        float(luaL_checknumber(L, 4))};
    return 0;
}
static int LuaTransformGetPosition(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) {
        lua_pushnumber(L, 0); lua_pushnumber(L, 0); lua_pushnumber(L, 0);
        return 3;
    }
    lua_pushnumber(L, t->position.x);
    lua_pushnumber(L, t->position.y);
    lua_pushnumber(L, t->position.z);
    return 3;
}
static int LuaTransformSetRotation(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) return 0;
    t->rotation = float(luaL_checknumber(L, 2));
    return 0;
}
static int LuaTransformGetRotation(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    lua_pushnumber(L, t ? t->rotation : 0.0f);
    return 1;
}
static int LuaTransformSetScale(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) return 0;
    t->scale = NaraGame::Vec3{
        float(luaL_checknumber(L, 2)),
        float(luaL_checknumber(L, 3)),
        float(luaL_checknumber(L, 4))};
    return 0;
}
static int LuaTransformGetScale(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) {
        lua_pushnumber(L, 1); lua_pushnumber(L, 1); lua_pushnumber(L, 1);
        return 3;
    }
    lua_pushnumber(L, t->scale.x);
    lua_pushnumber(L, t->scale.y);
    lua_pushnumber(L, t->scale.z);
    return 3;
}
// transform.translate(entity, dx, dy, dz) -- convenience for the
// common "advance by (dx, dy, dz) this frame" pattern so user
// scripts don't have to round-trip the full position triple.
static int LuaTransformTranslate(lua_State* L) {
    auto* t = FindTransform(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!t) return 0;
    t->position.x += float(luaL_checknumber(L, 2));
    t->position.y += float(luaL_checknumber(L, 3));
    t->position.z += float(luaL_checknumber(L, 4));
    return 0;
}

// rigidbody.set_velocity / get_velocity / add_force /
// set_gravity / get_gravity / set_drag / get_drag. All vector
// values are 2D world units / second. add_force is an impulse
// (instantaneously bumps velocity); ongoing forces should set
// gravity instead. Missing Rigidbody2D component is a silent
// no-op; getters return zero/empty defaults.
static int LuaRigidbodySetVelocity(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!r) return 0;
    r->velocity.x = float(luaL_checknumber(L, 2));
    r->velocity.y = float(luaL_checknumber(L, 3));
    return 0;
}
static int LuaRigidbodyGetVelocity(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!r) { lua_pushnumber(L, 0); lua_pushnumber(L, 0); return 2; }
    lua_pushnumber(L, r->velocity.x);
    lua_pushnumber(L, r->velocity.y);
    return 2;
}
static int LuaRigidbodyAddForce(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!r) return 0;
    r->velocity.x += float(luaL_checknumber(L, 2));
    r->velocity.y += float(luaL_checknumber(L, 3));
    return 0;
}
static int LuaRigidbodySetGravity(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!r) return 0;
    r->gravity.x = float(luaL_checknumber(L, 2));
    r->gravity.y = float(luaL_checknumber(L, 3));
    return 0;
}
static int LuaRigidbodyGetGravity(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!r) { lua_pushnumber(L, 0); lua_pushnumber(L, 0); return 2; }
    lua_pushnumber(L, r->gravity.x);
    lua_pushnumber(L, r->gravity.y);
    return 2;
}
static int LuaRigidbodySetDrag(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!r) return 0;
    r->drag = float(luaL_checknumber(L, 2));
    if (r->drag < 0.0f) r->drag = 0.0f;
    return 0;
}
static int LuaRigidbodyGetDrag(lua_State* L) {
    auto* r = FindRigidbody(HostFromUpvalue(L), luaL_checkstring(L, 1));
    lua_pushnumber(L, r ? r->drag : 0.0);
    return 1;
}

// animator.set_bool / get_bool / set_float / get_float / set_int /
// get_int / set_trigger / set_vec2 / get_vec2 / set_color /
// get_color / set_string / get_string. Setters return nothing;
// getters return the requested value (Vec2 returns x, y -- Color
// returns r, g, b, a -- in stack order). Missing entities + missing
// AnimatorComponents are silent no-ops; missing parameter entries
// fall back to a zero / empty default on read.
static int LuaAnimatorSetBool(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    an->paramBools[luaL_checkstring(L, 2)] = lua_toboolean(L, 3) != 0;
    return 0;
}
static int LuaAnimatorGetBool(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) { lua_pushboolean(L, 0); return 1; }
    auto it = an->paramBools.find(luaL_checkstring(L, 2));
    lua_pushboolean(L, it != an->paramBools.end() && it->second);
    return 1;
}
static int LuaAnimatorSetFloat(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    an->paramFloats[luaL_checkstring(L, 2)] =
        float(luaL_checknumber(L, 3));
    return 0;
}
static int LuaAnimatorGetFloat(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) { lua_pushnumber(L, 0.0); return 1; }
    auto it = an->paramFloats.find(luaL_checkstring(L, 2));
    lua_pushnumber(L,
        it != an->paramFloats.end() ? it->second : 0.0f);
    return 1;
}
static int LuaAnimatorSetInt(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    an->paramInts[luaL_checkstring(L, 2)] =
        int(luaL_checkinteger(L, 3));
    return 0;
}
static int LuaAnimatorGetInt(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) { lua_pushinteger(L, 0); return 1; }
    auto it = an->paramInts.find(luaL_checkstring(L, 2));
    lua_pushinteger(L,
        it != an->paramInts.end() ? it->second : 0);
    return 1;
}
static int LuaAnimatorSetTrigger(lua_State* L) {
    // Pulses the trigger -- the M5c10 controller runtime
    // auto-resets it to false the moment the firing transition
    // consumes it.
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    an->paramBools[luaL_checkstring(L, 2)] = true;
    return 0;
}
static int LuaAnimatorSetVec2(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    NaraGame::Vec2 v{
        float(luaL_checknumber(L, 3)),
        float(luaL_checknumber(L, 4))};
    an->paramVec2[luaL_checkstring(L, 2)] = v;
    return 0;
}
static int LuaAnimatorGetVec2(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) { lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0); return 2; }
    auto it = an->paramVec2.find(luaL_checkstring(L, 2));
    if (it == an->paramVec2.end()) {
        lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0);
    } else {
        lua_pushnumber(L, it->second.x);
        lua_pushnumber(L, it->second.y);
    }
    return 2;
}
static int LuaAnimatorSetColor(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    NaraGame::Color c{
        float(luaL_checknumber(L, 3)),
        float(luaL_checknumber(L, 4)),
        float(luaL_checknumber(L, 5)),
        float(luaL_checknumber(L, 6))};
    an->paramColors[luaL_checkstring(L, 2)] = c;
    return 0;
}
static int LuaAnimatorGetColor(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) {
        lua_pushnumber(L, 0); lua_pushnumber(L, 0);
        lua_pushnumber(L, 0); lua_pushnumber(L, 0);
        return 4;
    }
    auto it = an->paramColors.find(luaL_checkstring(L, 2));
    if (it == an->paramColors.end()) {
        lua_pushnumber(L, 0); lua_pushnumber(L, 0);
        lua_pushnumber(L, 0); lua_pushnumber(L, 0);
    } else {
        lua_pushnumber(L, it->second.r);
        lua_pushnumber(L, it->second.g);
        lua_pushnumber(L, it->second.b);
        lua_pushnumber(L, it->second.a);
    }
    return 4;
}
static int LuaAnimatorSetString(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) return 0;
    an->paramStrings[luaL_checkstring(L, 2)] =
        luaL_checkstring(L, 3);
    return 0;
}
static int LuaAnimatorGetString(lua_State* L) {
    auto* an = FindAnimator(HostFromUpvalue(L), luaL_checkstring(L, 1));
    if (!an) { lua_pushstring(L, ""); return 1; }
    auto it = an->paramStrings.find(luaL_checkstring(L, 2));
    lua_pushstring(L,
        it != an->paramStrings.end() ? it->second.c_str() : "");
    return 1;
}

// animator.current_state(entity) -> string. Returns the name of
// the AnimatorController's currently-active state, or "" when
// the entity has no animator / no controller / a controller-
// less Animator that just plays a single clip. Lets scripts
// react to state-machine transitions ("did I just enter the
// Hit state?") without rebuilding the controller graph in Lua.
static int LuaAnimatorCurrentState(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    auto* an = FindAnimator(host, luaL_checkstring(L, 1));
    if (!an || an->currentState < 0 || !an->controller.IsValid()) {
        lua_pushstring(L, ""); return 1;
    }
    AssetDatabase* db = host ? host->BoundAssetDatabase() : nullptr;
    if (!db) { lua_pushstring(L, ""); return 1; }
    AnimatorControllerAsset* ctrl = db->GetAnimatorController(an->controller);
    if (!ctrl || an->currentState >= int(ctrl->states.size())) {
        lua_pushstring(L, ""); return 1;
    }
    lua_pushstring(L, ctrl->states[an->currentState].name.c_str());
    return 1;
}

// animator.in_state(entity, name) -> bool. Convenience over
// current_state for the common "are we still in this state?"
// branch.
static int LuaAnimatorInState(lua_State* L) {
    ScriptHost* host = HostFromUpvalue(L);
    auto* an = FindAnimator(host, luaL_checkstring(L, 1));
    const char* want = luaL_checkstring(L, 2);
    if (!an || an->currentState < 0 || !an->controller.IsValid()) {
        lua_pushboolean(L, 0); return 1;
    }
    AssetDatabase* db = host ? host->BoundAssetDatabase() : nullptr;
    if (!db) { lua_pushboolean(L, 0); return 1; }
    AnimatorControllerAsset* ctrl = db->GetAnimatorController(an->controller);
    if (!ctrl || an->currentState >= int(ctrl->states.size())) {
        lua_pushboolean(L, 0); return 1;
    }
    lua_pushboolean(L,
        ctrl->states[an->currentState].name == want ? 1 : 0);
    return 1;
}

// `print(...)` in script land lands here. Concatenates the args
// like the stock Lua print does + pushes the joined line into the
// host's output log.
static int LuaPrintRedirect(lua_State* L) {
    ScriptHost* host = static_cast<ScriptHost*>(
        lua_touserdata(L, lua_upvalueindex(1)));
    if (!host) return 0;
    const int n = lua_gettop(L);
    std::string line;
    for (int i = 1; i <= n; ++i) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        if (i > 1) line += '\t';
        line.append(s, len);
        lua_pop(L, 1);
    }
    host->AppendLine(line);
    return 0;
}

// Game-dev math helpers that extend Lua's stdlib `math` table.
// Authored as pure Lua so the bootstrap doubles as documentation +
// new helpers cost zero C++ surface. User scripts can override
// any of these by assigning a new function back into `math.*`.
static const char* kMathHelpers =
    "function math.lerp(a, b, t) return a + (b - a) * t end\n"
    "function math.clamp(x, lo, hi)\n"
    "  if x < lo then return lo end\n"
    "  if x > hi then return hi end\n"
    "  return x\n"
    "end\n"
    "function math.sign(x)\n"
    "  if x > 0 then return 1 end\n"
    "  if x < 0 then return -1 end\n"
    "  return 0\n"
    "end\n"
    "function math.smoothstep(e0, e1, x)\n"
    "  if e0 == e1 then return 0 end\n"
    "  local t = math.clamp((x - e0) / (e1 - e0), 0, 1)\n"
    "  return t * t * (3 - 2 * t)\n"
    "end\n"
    "function math.distance(x1, y1, x2, y2)\n"
    "  local dx, dy = x2 - x1, y2 - y1\n"
    "  return math.sqrt(dx * dx + dy * dy)\n"
    "end\n"
    "function math.length(x, y)\n"
    "  return math.sqrt(x * x + y * y)\n"
    "end\n"
    "function math.normalize(x, y)\n"
    "  local len = math.sqrt(x * x + y * y)\n"
    "  if len < 1e-6 then return 0, 0 end\n"
    "  return x / len, y / len\n"
    "end\n"
    "function math.dot(x1, y1, x2, y2)\n"
    "  return x1 * x2 + y1 * y2\n"
    "end\n";

// Minimal `ui.*` table -- a button hit-test helper, not a retained-
// mode widget system. A "button" is just any SpriteRenderer-bearing
// entity; ui.hit_test(sx, sy) converts the screen-space point (e.g.
// a mouse click) to world space via camera.screen_to_world and
// returns whichever entity's sprite rect contains it (via
// scene.entity_at), same name-or-"" contract as entity_at. Authored
// in Lua, like the math.* helpers, so it costs no new C++ bindings
// beyond camera.screen_to_world / scene.entity_at.
static const char* kUiHelpers =
    "ui = ui or {}\n"
    "function ui.hit_test(sx, sy)\n"
    "  local wx, wy = camera.screen_to_world(sx, sy)\n"
    "  return scene.entity_at(wx, wy)\n"
    "end\n";

// Default OnAnimationEvent handler. Mirrors the M6c1 stub format so
// the Console pane reads the same with or without a vendored Lua;
// user scripts can later overwrite this global with their own
// implementation.
static const char* kDefaultBootstrap =
    "function OnAnimationEvent(entity, anim, event,\n"
    "                          s, f, i, b,\n"
    "                          vx, vy, r, g, bl, a)\n"
    "    local has_args = (s ~= '' or f ~= 0 or i ~= 0 or b\n"
    "                      or vx ~= 0 or vy ~= 0 or a ~= 0)\n"
    "    if has_args then\n"
    "        print(string.format(\n"
    "            '[lua] %s.%s.%s(\\\"%s\\\", %.3f, %d, %s, "
                "(%.2f,%.2f), (%.2f,%.2f,%.2f,%.2f))',\n"
    "            entity, anim, event, s, f, i, tostring(b),\n"
    "            vx, vy, r, g, bl, a))\n"
    "    else\n"
    "        print(string.format('[lua] %s.%s.%s()',\n"
    "            entity, anim, event))\n"
    "    end\n"
    "end\n";

ScriptHost::ScriptHost() {
    lua_State* L = luaL_newstate();
    if (!L) return;
    m_lua = L;
    luaL_openlibs(L);
    // Replace print with our log-redirector. The host pointer
    // travels as an upvalue so the C callback can find us.
    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, LuaPrintRedirect, 1);
    lua_setglobal(L, "print");
    // Register the `animator` table. Every callback shares the
    // same `this` pointer as a closure upvalue so the C side can
    // find its way back to the bound scene without globals.
    static const luaL_Reg kAnimatorApi[] = {
        {"set_bool",    LuaAnimatorSetBool},
        {"get_bool",    LuaAnimatorGetBool},
        {"set_float",   LuaAnimatorSetFloat},
        {"get_float",   LuaAnimatorGetFloat},
        {"set_int",     LuaAnimatorSetInt},
        {"get_int",     LuaAnimatorGetInt},
        {"set_trigger", LuaAnimatorSetTrigger},
        {"set_vec2",    LuaAnimatorSetVec2},
        {"get_vec2",    LuaAnimatorGetVec2},
        {"set_color",   LuaAnimatorSetColor},
        {"get_color",   LuaAnimatorGetColor},
        {"set_string",    LuaAnimatorSetString},
        {"get_string",    LuaAnimatorGetString},
        {"current_state", LuaAnimatorCurrentState},
        {"in_state",      LuaAnimatorInState},
        {nullptr,       nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kAnimatorApi, 1);
    lua_setglobal(L, "animator");
    static const luaL_Reg kTransformApi[] = {
        {"set_position", LuaTransformSetPosition},
        {"get_position", LuaTransformGetPosition},
        {"set_rotation", LuaTransformSetRotation},
        {"get_rotation", LuaTransformGetRotation},
        {"set_scale",    LuaTransformSetScale},
        {"get_scale",    LuaTransformGetScale},
        {"translate",    LuaTransformTranslate},
        {nullptr,        nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kTransformApi, 1);
    lua_setglobal(L, "transform");
    static const luaL_Reg kRigidbodyApi[] = {
        {"set_velocity", LuaRigidbodySetVelocity},
        {"get_velocity", LuaRigidbodyGetVelocity},
        {"add_force",    LuaRigidbodyAddForce},
        {"set_gravity",  LuaRigidbodySetGravity},
        {"get_gravity",  LuaRigidbodyGetGravity},
        {"set_drag",     LuaRigidbodySetDrag},
        {"get_drag",     LuaRigidbodyGetDrag},
        {nullptr,        nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kRigidbodyApi, 1);
    lua_setglobal(L, "rigidbody");
    static const luaL_Reg kSpriteApi[] = {
        {"set_color",      LuaSpriteSetColor},
        {"get_color",      LuaSpriteGetColor},
        {"set_alpha",      LuaSpriteSetAlpha},
        {"get_alpha",      LuaSpriteGetAlpha},
        {"set_sub_sprite", LuaSpriteSetSubSprite},
        {"get_sub_sprite", LuaSpriteGetSubSprite},
        {"set_flip_x",     LuaSpriteSetFlipX},
        {"get_flip_x",     LuaSpriteGetFlipX},
        {"set_flip_y",     LuaSpriteSetFlipY},
        {"get_flip_y",     LuaSpriteGetFlipY},
        {"set_size",       LuaSpriteSetSize},
        {"get_size",       LuaSpriteGetSize},
        {"set_quad",       LuaSpriteSetQuad},
        {"reset_quad",     LuaSpriteResetQuad},
        {"set_uv_rect",    LuaSpriteSetUVRect},
        {"set_order",      LuaSpriteSetOrder},
        {"get_order",      LuaSpriteGetOrder},
        {nullptr,          nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kSpriteApi, 1);
    lua_setglobal(L, "sprite");
    static const luaL_Reg kTextApi[] = {
        {"set_string", LuaTextSetString},
        {"get_string", LuaTextGetString},
        {"set_color",  LuaTextSetColor},
        {"get_color",  LuaTextGetColor},
        {nullptr,      nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kTextApi, 1);
    lua_setglobal(L, "text");
    static const luaL_Reg kTilemapApi[] = {
        {"get_tile",      LuaTilemapGetTile},
        {"set_tile",      LuaTilemapSetTile},
        {"clear_tile",    LuaTilemapClearTile},
        {"has_tile",      LuaTilemapHasTile},
        {"world_to_cell", LuaTilemapWorldToCell},
        {nullptr,         nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kTilemapApi, 1);
    lua_setglobal(L, "tilemap");
    static const luaL_Reg kInputApi[] = {
        {"is_key_down",       LuaInputIsKeyDown},
        {"is_key_pressed",    LuaInputIsKeyPressed},
        {"is_key_released",   LuaInputIsKeyReleased},
        {"mouse_position",    LuaInputMousePosition},
        {"is_mouse_down",     LuaInputIsMouseDown},
        {"is_mouse_pressed",  LuaInputIsMousePressed},
        {"is_mouse_released", LuaInputIsMouseReleased},
        {"mouse_wheel",       LuaInputMouseWheel},
        {"is_gamepad_connected", LuaInputGamepadConnected},
        {"is_gamepad_down",      LuaInputGamepadDown},
        {"is_gamepad_pressed",   LuaInputGamepadPressed},
        {"is_gamepad_released",  LuaInputGamepadReleased},
        {"gamepad_axis",         LuaInputGamepadAxis},
        {"bind",              LuaInputBind},
        {"unbind",            LuaInputUnbind},
        {"binding",           LuaInputBinding},
        {"is_action_down",    LuaInputIsActionDown},
        {"is_action_pressed", LuaInputIsActionPressed},
        {"is_action_released",LuaInputIsActionReleased},
        {nullptr,             nullptr},
    };
    lua_newtable(L);
    // No upvalue needed -- ImGui's input state lives in a thread-
    // local context the callbacks reach through ImGui::*. We pass
    // a zero closure count so luaL_setfuncs doesn't try to pop a
    // missing upvalue from the stack.
    luaL_setfuncs(L, kInputApi, 0);
    lua_setglobal(L, "input");
    static const luaL_Reg kAppApi[] = {
        {"quit", LuaAppQuit},
        {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, kAppApi, 0);
    lua_setglobal(L, "app");
    static const luaL_Reg kScreenApi[] = {
        {"set_resolution", LuaScreenSetResolution},
        {"set_mode", LuaScreenSetMode}, {"mode", LuaScreenMode},
        {"width", LuaScreenWidth}, {"height", LuaScreenHeight},
        {"fullscreen", LuaScreenFullscreen}, {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, kScreenApi, 0);
    lua_setglobal(L, "screen");
    static const luaL_Reg kTimeApi[] = {
        {"delta",       LuaTimeDelta},
        {"elapsed",     LuaTimeElapsed},
        {"frame_count", LuaTimeFrameCount},
        {"fps",         LuaTimeFps},
        {nullptr,       nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kTimeApi, 1);
    lua_setglobal(L, "time");
    // M8c1 audio table -- single-voice PlaySound MVP. The
    // closure carries `this` so the binding can resolve
    // project-relative paths through the asset DB without
    // bouncing through a global.
    static const luaL_Reg kAudioApi[] = {
        {"play",              LuaAudioPlay},
        {"stop",              LuaAudioStop},
        {"play_music",        LuaAudioPlayMusic},
        {"stop_music",        LuaAudioStopMusic},
        {"set_bus_volume",    LuaAudioSetBusVolume},
        {"get_bus_volume",    LuaAudioGetBusVolume},
        {"spawn",             LuaAudioSpawn},
        {"stop_voice",        LuaAudioStopVoice},
        {"pause_voice",       LuaAudioPauseVoice},
        {"resume_voice",      LuaAudioResumeVoice},
        {"set_voice_volume",  LuaAudioSetVoiceVolume},
        {"is_voice_playing",  LuaAudioIsVoicePlaying},
        {"play_positional",   LuaAudioPlayPositional},
        {"set_reverb_wet",    LuaAudioSetReverbWet},
        {"get_reverb_wet",    LuaAudioGetReverbWet},
        {nullptr,             nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kAudioApi, 1);
    lua_setglobal(L, "audio");
    // M9c3 particle table. Same upvalue idiom as audio --
    // every binding takes the target entity name as its
    // first argument + resolves through ScriptHost::BoundScene.
    static const luaL_Reg kParticleApi[] = {
        {"emit",               LuaParticleEmit},
        {"clear",              LuaParticleClear},
        {"set_emission_rate",  LuaParticleSetEmissionRate},
        {"get_count",          LuaParticleGetCount},
        {"set_playing",        LuaParticleSetPlaying},
        {"is_playing",         LuaParticleIsPlaying},
        {nullptr,              nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kParticleApi, 1);
    lua_setglobal(L, "particle");
    // M9c11 camera table. Same upvalue idiom; every binding
    // resolves the named entity through ScriptHost::BoundScene.
    static const luaL_Reg kCameraApi[] = {
        {"set_zoom",     LuaCameraSetZoom},
        {"get_zoom",     LuaCameraGetZoom},
        {"set_priority", LuaCameraSetPriority},
        {"get_priority", LuaCameraGetPriority},
        {"get_active",   LuaCameraGetActive},
        {"screen_to_world", LuaCameraScreenToWorld},
        {nullptr,        nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kCameraApi, 1);
    lua_setglobal(L, "camera");
    // M9c16 game-state save / load. `state` is an empty
    // plain Lua table the script writes into freely; the
    // five `savegame.*` functions read + write that table
    // to saves/<slot>.json on disk. Two namespaces so users
    // can't accidentally clobber savegame.save by writing
    // `state.save = my_data`.
    lua_newtable(L);
    lua_setglobal(L, "state");
    static const luaL_Reg kSavegameApi[] = {
        {"save",         LuaStateSave},
        {"load",         LuaStateLoad},
        {"clear",        LuaStateClear},
        {"exists",       LuaStateExists},
        {"delete_slot",  LuaStateDeleteSlot},
        {nullptr,        nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, kSavegameApi, 0);
    lua_setglobal(L, "savegame");
    // M10c1 settings overlay. Pure visibility flag -- the panel
    // itself is rendered by EditorApp::DrawSettingsPanel() which
    // polls ScriptHost::IsSettingsVisible() each frame in both
    // editor + standalone modes. The closure carries `this` so
    // every callback can flip the host's flag without a global.
    static const luaL_Reg kSettingsApi[] = {
        {"show",       LuaSettingsShow},
        {"hide",       LuaSettingsHide},
        {"toggle",     LuaSettingsToggle},
        {"is_visible", LuaSettingsIsVisible},
        {nullptr,      nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kSettingsApi, 1);
    lua_setglobal(L, "settings");
    // M11c3 custom component registry. Lua-side custom types
    // live next to the built-in ComponentRegistry via a fallback
    // factory installed below (see ComponentRegistry::SetFallback).
    // The `component.*` table is the script-visible surface that
    // registers types + reads / writes their fields.
    static const luaL_Reg kComponentApi[] = {
        {"register", LuaComponentRegister},
        {"get",      LuaComponentGet},
        {"set",      LuaComponentSet},
        {"types",    LuaComponentTypes},
        {nullptr,    nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kComponentApi, 1);
    lua_setglobal(L, "component");

    // Install the fallback that ComponentRegistry::Create calls
    // when the requested typeName isn't built-in. We mint a
    // LuaComponent with that typeName + seed it with whichever
    // defaults `component.register` recorded (empty object if
    // the type was never registered -- the scene loader may
    // populate fields itself if it's deserialising a saved
    // custom component). The lambda captures by value so
    // teardown ordering doesn't matter.
    ComponentRegistry::Get().SetFallback(
        [](const std::string& typeName) -> std::unique_ptr<Component> {
            auto& defaults = CustomComponentDefaults();
            auto it = defaults.find(typeName);
            if (it == defaults.end()) {
                // Unknown to both built-in registry + custom
                // table; keep returning null so callers that
                // expect a "create failed" signal still get it.
                // The scene loader treats a missing custom type
                // as a recoverable warning -- the component is
                // dropped but the rest of the entity loads.
                return nullptr;
            }
            auto lc = std::make_unique<LuaComponent>(typeName);
            lc->Fields() = it->second;
            return lc;
        });

    // M10c5 dialog overlay. EditorApp::DrawDialogPanel polls
    // IsDialogVisible() + reads text + choices each frame; the
    // panel writes the picked button index back into the host
    // via SetDialogResult on click, which Lua reads through
    // dialog.last_choice(). Same upvalue idiom as settings.
    static const luaL_Reg kDialogApi[] = {
        {"show",        LuaDialogShow},
        {"choices",     LuaDialogChoices},
        {"hide",        LuaDialogHide},
        {"is_visible",  LuaDialogIsVisible},
        {"last_choice", LuaDialogLastChoice},
        {nullptr,       nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kDialogApi, 1);
    lua_setglobal(L, "dialog");
    static const luaL_Reg kSceneApi[] = {
        {"create_entity",     LuaSceneCreateEntity},
        {"destroy_entity",    LuaSceneDestroyEntity},
        {"find",              LuaSceneFind},
        {"entity_count",      LuaSceneEntityCount},
        {"all_entities",      LuaSceneAllEntities},
        {"add_component",     LuaSceneAddComponent},
        {"has_component",     LuaSceneHasComponent},
        {"remove_component",  LuaSceneRemoveComponent},
        {"set_enabled",       LuaSceneSetEnabled},
        {"is_enabled",        LuaSceneIsEnabled},
        {"parent_of",         LuaSceneParentOf},
        {"children_of",       LuaSceneChildrenOf},
        {"set_parent",        LuaSceneSetParent},
        {"destroy_self",      LuaSceneDestroySelf},
        {"entity_at",         LuaSceneEntityAt},
        {"find_by_component", LuaSceneFindByComponent},
        {"broadcast",         LuaSceneBroadcast},
        {"raycast",           LuaSceneRaycast},
        {"overlap_box",       LuaSceneOverlapBox},
        {"overlap_circle",    LuaSceneOverlapCircle},
        {"find_path",         LuaSceneFindPath},
        {"load",              LuaSceneLoad},
        {nullptr,             nullptr},
    };
    lua_newtable(L);
    lua_pushlightuserdata(L, this);
    luaL_setfuncs(L, kSceneApi, 1);
    lua_setglobal(L, "scene");
    if (luaL_dostring(L, kDefaultBootstrap) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine(std::string("[lua-error] bootstrap: ") +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    if (luaL_dostring(L, kMathHelpers) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine(std::string("[lua-error] math helpers: ") +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    if (luaL_dostring(L, kUiHelpers) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine(std::string("[lua-error] ui helpers: ") +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

// Tries the `<entryFunction>_<suffix>` global first when an entry
// function is set, then falls back to the bare `On<suffix>`
// global. Returns the actual name placed on top of the Lua stack
// (caller is responsible for popping or pcall'ing); returns empty
// when neither candidate is a function (caller must pop the
// trailing nil itself).
static std::string PushLifecycleHook(lua_State* L,
                                     const std::string& entryFunction,
                                     const char* suffix) {
    if (!entryFunction.empty()) {
        const std::string entryName = entryFunction + "_" + suffix;
        lua_getglobal(L, entryName.c_str());
        if (lua_isfunction(L, -1)) return entryName;
        lua_pop(L, 1);
    }
    const std::string fallback = std::string("On") + suffix;
    lua_getglobal(L, fallback.c_str());
    if (lua_isfunction(L, -1)) return fallback;
    return std::string{};
}

void ScriptHost::CallOnStart(const std::string& entityName,
                             const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "Start");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnUpdate(const std::string& entityName,
                              float dt,
                              const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "Update");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushnumber(L, dt);
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnFixedUpdate(const std::string& entityName,
                                   float dt,
                                   const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "FixedUpdate");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushnumber(L, dt);
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnDestroy(const std::string& entityName,
                               const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "Destroy");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnEnable(const std::string& entityName,
                              const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "Enable");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnDisable(const std::string& entityName,
                               const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "Disable");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnTriggerEnter(const std::string& entityName,
                                    const std::string& otherName,
                                    const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "TriggerEnter");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnTriggerStay(const std::string& entityName,
                                   const std::string& otherName,
                                   const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "TriggerStay");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnTriggerExit(const std::string& entityName,
                                   const std::string& otherName,
                                   const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "TriggerExit");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

// Helper shared by the three Collision dispatchers -- same body
// as the Trigger trio with a configurable suffix.
namespace {
void DispatchTwoArgHook(void* luaState, std::string* dispatchEntity,
                        std::vector<std::string>* outputLog,
                        const std::string& entityName,
                        const std::string& otherName,
                        const std::string& entryFunction,
                        const char* suffix) {
    if (!luaState) return;
    lua_State* L = static_cast<lua_State*>(luaState);
    std::string fn = PushLifecycleHook(L, entryFunction, suffix);
    if (fn.empty()) { lua_pop(L, 1); return; }
    *dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        outputLog->push_back("[lua-error] " + fn + ": " +
                             (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    dispatchEntity->clear();
}
} // namespace

void ScriptHost::CallOnCollisionEnter(const std::string& entityName,
                                      const std::string& otherName,
                                      const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "CollisionEnter");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnCollisionStay(const std::string& entityName,
                                     const std::string& otherName,
                                     const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "CollisionStay");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

void ScriptHost::CallOnCollisionExit(const std::string& entityName,
                                     const std::string& otherName,
                                     const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    std::string fn = PushLifecycleHook(L, entryFunction, "CollisionExit");
    if (fn.empty()) { lua_pop(L, 1); return; }
    m_dispatchEntity = entityName;
    lua_pushstring(L, entityName.c_str());
    lua_pushstring(L, otherName.c_str());
    if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + fn + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

bool ScriptHost::LoadFile(const std::string& absolutePath,
                          const std::string& displayName) {
    if (!m_lua) return false;
    lua_State* L = static_cast<lua_State*>(m_lua);
    // M9c17 vfs hook: if a pak is mounted + this script lives
    // inside it (key = displayName), load straight from RAM.
    // The disk fopen fallback handles the editor + extracted
    // standalone paths where the script also exists on disk.
    if (SceneEditor::IsPakMounted()) {
        std::vector<uint8_t> mem;
        if (SceneEditor::ReadFromPak(displayName, mem)) {
            if (luaL_loadbuffer(L,
                    mem.empty()
                        ? ""
                        : reinterpret_cast<const char*>(&mem[0]),
                    mem.size(),
                    displayName.c_str()) != LUA_OK) {
                const char* err = lua_tostring(L, -1);
                AppendLine("[lua-error] " + displayName +
                           " load(pak): " +
                           (err ? err : "<no message>"));
                lua_pop(L, 1);
                return false;
            }
            if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
                const char* err = lua_tostring(L, -1);
                AppendLine("[lua-error] " + displayName +
                           " run(pak): " +
                           (err ? err : "<no message>"));
                lua_pop(L, 1);
                return false;
            }
            AppendLine("[lua-pak] loaded " + displayName);
            return true;
        }
    }
    if (luaL_loadfile(L, absolutePath.c_str()) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + displayName + " load: " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
        return false;
    }
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + displayName + " run: " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
        return false;
    }
    AppendLine("[lua] loaded " + displayName);
    return true;
}

bool ScriptHost::LoadString(const std::string& code,
                            const std::string& displayName) {
    if (!m_lua) return false;
    lua_State* L = static_cast<lua_State*>(m_lua);
    if (luaL_loadbuffer(L, code.c_str(), code.size(),
                         displayName.c_str()) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + displayName + " load: " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
        return false;
    }
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + displayName + " run: " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
        return false;
    }
    AppendLine("[lua] loaded " + displayName);
    return true;
}

ScriptHost::~ScriptHost() {
    if (m_lua) {
        lua_close(static_cast<lua_State*>(m_lua));
        m_lua = nullptr;
    }
}

void ScriptHost::OnAnimationEvent(
    const std::string& entityName,
    const std::string& animationName,
    const AnimationEvent& event,
    const std::string& entryFunction) {
    if (!m_lua) return;
    lua_State* L = static_cast<lua_State*>(m_lua);
    // Prefer the per-entity entry function. If it isn't a valid
    // function fall back to the global OnAnimationEvent so the
    // bootstrap still catches the dispatch.
    std::string usedName;
    if (!entryFunction.empty()) {
        lua_getglobal(L, entryFunction.c_str());
        if (lua_isfunction(L, -1)) {
            usedName = entryFunction;
        } else {
            lua_pop(L, 1);
        }
    }
    if (usedName.empty()) {
        lua_getglobal(L, "OnAnimationEvent");
        if (!lua_isfunction(L, -1)) {
            // Tolerate a user script that nuked the global by
            // quietly dropping the dispatch.
            lua_pop(L, 1);
            return;
        }
        usedName = "OnAnimationEvent";
    }
    m_dispatchEntity = entityName;
    lua_pushstring (L, entityName.c_str());
    lua_pushstring (L, animationName.c_str());
    lua_pushstring (L, event.name.c_str());
    lua_pushstring (L, event.stringArg.c_str());
    lua_pushnumber (L, event.floatArg);
    lua_pushinteger(L, event.intArg);
    lua_pushboolean(L, event.boolArg ? 1 : 0);
    lua_pushnumber (L, event.vec2Arg.x);
    lua_pushnumber (L, event.vec2Arg.y);
    lua_pushnumber (L, event.colorArg.r);
    lua_pushnumber (L, event.colorArg.g);
    lua_pushnumber (L, event.colorArg.b);
    lua_pushnumber (L, event.colorArg.a);
    if (lua_pcall(L, 13, 0, 0) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        AppendLine("[lua-error] " + usedName + ": " +
                   (err ? err : "<no message>"));
        lua_pop(L, 1);
    }
    m_dispatchEntity.clear();
}

// M10c1 settings overlay action binding accessors. The underlying
// table lives in the anonymous helper above (ActionBindings()); these
// members are the public-API view EditorApp uses to render the
// in-game rebind UI. SetActionBinding is wired through the same map
// Lua's `input.bind` writes to, so editor + script edits unify.
void ScriptHost::SetActionBinding(const std::string& action,
                                  const std::string& key) {
    if (action.empty() || key.empty()) return;
    // Single-key setter used by the M10c1 rebind overlay: replace
    // whatever list was there with a one-key list. Callers wanting
    // to add rather than replace should build the vector themselves
    // + write it through the multi-key input.bind API in Lua.
    ActionBindings()[action] = std::vector<std::string>{ key };
}

std::string ScriptHost::ActionBinding(const std::string& action) const {
    const auto& map = ActionBindingsConst();
    auto it = map.find(action);
    if (it == map.end() || it->second.empty()) return std::string{};
    // Join keys with ", " so the rebind widget renders the whole
    // multi-key binding as one row (e.g. "a, Left").
    std::string joined;
    for (size_t i = 0; i < it->second.size(); ++i) {
        if (i) joined += ", ";
        joined += it->second[i];
    }
    return joined;
}

std::vector<std::pair<std::string, std::string>>
ScriptHost::AllActionBindings() const {
    std::vector<std::pair<std::string, std::string>> out;
    const auto& map = ActionBindingsConst();
    out.reserve(map.size());
    for (const auto& kv : map) {
        std::string joined;
        for (size_t i = 0; i < kv.second.size(); ++i) {
            if (i) joined += ", ";
            joined += kv.second[i];
        }
        out.emplace_back(kv.first, std::move(joined));
    }
    std::sort(out.begin(), out.end(),
              [](const auto& a, const auto& b) {
                  return a.first < b.first;
              });
    return out;
}

#else
// -----------------------------------------------------------------
// Stub fallback (M6c1). Used when third_party/lua isn't vendored.
// Formats the dispatch as a `[script]` "function call" string so
// the Console pane still shows something meaningful.
// -----------------------------------------------------------------

ScriptHost::ScriptHost()  = default;
ScriptHost::~ScriptHost() = default;

void ScriptHost::CallOnStart(const std::string&,
                             const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnUpdate(const std::string&, float,
                              const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnFixedUpdate(const std::string&, float,
                                   const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnDestroy(const std::string&,
                               const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnEnable(const std::string&,
                              const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnDisable(const std::string&,
                               const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnTriggerEnter(const std::string&, const std::string&,
                                    const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnTriggerStay (const std::string&, const std::string&,
                                    const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnTriggerExit (const std::string&, const std::string&,
                                    const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnCollisionEnter(const std::string&, const std::string&,
                                      const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnCollisionStay (const std::string&, const std::string&,
                                      const std::string&) { /* stub no-op */ }
void ScriptHost::CallOnCollisionExit (const std::string&, const std::string&,
                                      const std::string&) { /* stub no-op */ }

bool ScriptHost::LoadFile(const std::string&,
                          const std::string& displayName) {
    AppendLine("[script-stub] would load " + displayName +
               " (vendor Lua to enable)");
    return false;
}

bool ScriptHost::LoadString(const std::string&,
                            const std::string& displayName) {
    AppendLine("[script-stub] would load " + displayName +
               " (vendor Lua to enable)");
    return false;
}

void ScriptHost::OnAnimationEvent(
    const std::string& entityName,
    const std::string& animationName,
    const AnimationEvent& event,
    const std::string& entryFunction) {
    // Stub path: include the entry function in the prefix so the
    // editor still tells the user which fn would have been called
    // when Lua is eventually wired in.
    const std::string fn = entryFunction.empty()
        ? "OnAnimationEvent" : entryFunction;
    const bool hasArgs = !event.stringArg.empty() ||
                         event.floatArg != 0.0f  ||
                         event.intArg   != 0     ||
                         event.boolArg ||
                         event.vec2Arg.x != 0.0f || event.vec2Arg.y != 0.0f ||
                         event.colorArg.a != 0.0f;
    char buf[512];
    if (hasArgs) {
        std::snprintf(buf, sizeof(buf),
                      "[script:%s] %s.%s.%s(\"%s\", %.3f, %d, %s, "
                      "(%.2f,%.2f), (%.2f,%.2f,%.2f,%.2f))",
                      fn.c_str(),
                      entityName.c_str(),
                      animationName.c_str(),
                      event.name.c_str(),
                      event.stringArg.c_str(),
                      double(event.floatArg),
                      event.intArg,
                      event.boolArg ? "true" : "false",
                      double(event.vec2Arg.x),
                      double(event.vec2Arg.y),
                      double(event.colorArg.r),
                      double(event.colorArg.g),
                      double(event.colorArg.b),
                      double(event.colorArg.a));
    } else {
        std::snprintf(buf, sizeof(buf),
                      "[script:%s] %s.%s.%s()",
                      fn.c_str(),
                      entityName.c_str(),
                      animationName.c_str(),
                      event.name.c_str());
    }
    AppendLine(buf);
}

// M10c1 stub fallbacks. Without Lua there are no script-side bindings
// to wrap, but EditorApp still queries these so the settings overlay
// renders an empty (but functional) rebind list when the user vendored
// without Lua.
void ScriptHost::SetActionBinding(const std::string&,
                                  const std::string&) { /* stub no-op */ }

std::string ScriptHost::ActionBinding(const std::string&) const {
    return std::string{};
}

std::vector<std::pair<std::string, std::string>>
ScriptHost::AllActionBindings() const {
    return {};
}

#endif

} // namespace SceneEditor
