#include "internal.hpp"

namespace rbxexec {

static int l_gethiddenproperty(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    const char* prop = luaL_checkstring(L, 2);
    std::string key = std::string("__hidden:") + prop;
    bool hidden = rec->scriptable.find(std::string("hidden:") + prop) != rec->scriptable.end();
    auto pit = rec->propRefs.find(key);
    if (pit != rec->propRefs.end()) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, pit->second);
        lua_pushboolean(L, hidden ? 1 : 0);
        return 2;
    }
    auto sit = rec->props.find(key);
    if (sit != rec->props.end()) lua_pushstring(L, sit->second.c_str());
    else lua_pushnil(L);
    lua_pushboolean(L, hidden ? 1 : 0);
    return 2;
}

static int l_sethiddenproperty(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    const char* prop = luaL_checkstring(L, 2);
    std::string key = std::string("__hidden:") + prop;
    set_instance_prop(L, rec, key, 3);
    rec->scriptable[std::string("hidden:") + prop] = true;
    lua_pushboolean(L, 1);
    return 1;
}

static int l_isscriptable(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    const char* prop = luaL_checkstring(L, 2);
    auto it = rec->scriptable.find(prop);
    lua_pushboolean(L, (it != rec->scriptable.end() && it->second) ? 1 : 0);
    return 1;
}

static int l_setscriptable(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    const char* prop = luaL_checkstring(L, 2);
    bool state = lua_toboolean(L, 3) != 0;
    rec->scriptable[prop] = state;
    lua_pushboolean(L, 1);
    return 1;
}

void register_reflection(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"gethiddenproperty", l_gethiddenproperty},
        {"sethiddenproperty", l_sethiddenproperty},
        {"isscriptable", l_isscriptable},
        {"setscriptable", l_setscriptable},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

} // namespace rbxexec
