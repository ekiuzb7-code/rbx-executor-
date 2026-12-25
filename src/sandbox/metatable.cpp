#include "internal.hpp"

namespace rbxexec {

static int l_getrawmetatable(lua_State* L) {
    if (lua_getmetatable(L, 1)) return 1;
    lua_pushnil(L);
    return 1;
}

static int l_setrawmetatable(lua_State* L) {
    if (!lua_istable(L, 2) && !lua_isnil(L, 2)) luaL_typeerror(L, 2, "table or nil");
    lua_pushvalue(L, 2);
    lua_setmetatable(L, 1);
    lua_pushvalue(L, 1);
    return 1;
}

static int l_isreadonly(lua_State* L) {
    if (!lua_istable(L, 1)) luaL_typeerror(L, 1, "table");
    LuaTable* t = hvalue(luaA_toobject(L, 1));
    lua_pushboolean(L, luaH_getreadonly(t) ? 1 : 0);
    return 1;
}

static int l_setreadonly(lua_State* L) {
    if (!lua_istable(L, 1)) luaL_typeerror(L, 1, "table");
    LuaTable* t = hvalue(luaA_toobject(L, 1));
    luaH_setreadonly(L, t, lua_toboolean(L, 2) != 0);
    return 0;
}

static int l_getnamecallmethod(lua_State* L) {
    std::string m = get_current_namecall(L);
    if (m.empty()) { lua_pushnil(L); return 1; }
    lua_pushstring(L, m.c_str());
    return 1;
}

void register_metatable(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"getrawmetatable", l_getrawmetatable},
        {"setrawmetatable", l_setrawmetatable},
        {"isreadonly", l_isreadonly},
        {"setreadonly", l_setreadonly},
        {"getnamecallmethod", l_getnamecallmethod},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

}
