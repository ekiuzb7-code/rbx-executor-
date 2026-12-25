#include "internal.hpp"

namespace rbxexec {

static int l_identifyexecutor(lua_State* L) {
    lua_pushstring(L, "rbxexec");
    lua_pushstring(L, "1.0.0");
    return 2;
}

static int l_getthreadidentity(lua_State* L) {
    lua_pushinteger(L, get_identity(L));
    return 1;
}

static int l_setthreadidentity(lua_State* L) {
    int id = (int)luaL_checkinteger(L, 1);
    set_identity(L, id);
    return 0;
}

static int l_getthreadcontext(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (rt) {
        auto it = rt->threadContexts.find(L);
        if (it != rt->threadContexts.end()) {
            lua_pushinteger(L, it->second);
            return 1;
        }
    }
    lua_pushinteger(L, get_identity(L));
    return 1;
}

static int l_setthreadcontext(lua_State* L) {
    Runtime* rt = runtime_of(L);
    int id = (int)luaL_checkinteger(L, 1);
    if (rt) rt->threadContexts[L] = id;
    return 0;
}

void register_misc(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"identifyexecutor", l_identifyexecutor},
        {"getthreadidentity", l_getthreadidentity},
        {"setthreadidentity", l_setthreadidentity},
        {"getidentity", l_getthreadidentity},
        {"setidentity", l_setthreadidentity},
        {"getthreadcontext", l_getthreadcontext},
        {"setthreadcontext", l_setthreadcontext},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

}
