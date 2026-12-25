#include "internal.hpp"

namespace rbxexec {

static SignalConnection* find_conn(Runtime* rt, int ref) {
    if (!rt) return nullptr;
    for (auto& c : rt->connectionPool) if (c.lua_ref == ref) return &c;
    return nullptr;
}

static void push_conn_table(lua_State* L, Runtime* rt, SignalConnection* c) {
    lua_newtable(L);
    lua_pushinteger(L, c->lua_ref);
    lua_setfield(L, -2, "ConnRef");
    lua_pushstring(L, c->kind.c_str());
    lua_setfield(L, -2, "SignalKey");
    lua_pushboolean(L, c->enabled ? 1 : 0);
    lua_setfield(L, -2, "Enabled");
    lua_pushboolean(L, c->bOnce ? 1 : 0);
    lua_setfield(L, -2, "Once");
    lua_pushboolean(L, 1);
    lua_setfield(L, -2, "Connected");
    lua_rawgeti(L, LUA_REGISTRYINDEX, c->lua_ref);
    lua_setfield(L, -2, "Function");
    lua_pushcclosurek(L, [](lua_State* LL) -> int {
        Runtime* r = runtime_of(LL);
        if (!lua_istable(LL, 1)) return 0;
        lua_getfield(LL, 1, "ConnRef");
        int ref = (int)lua_tointeger(LL, -1);
        lua_pop(LL, 1);
        lua_getfield(LL, 1, "SignalKey");
        std::string key = lua_isstring(LL, -1) ? lua_tostring(LL, -1) : "";
        lua_pop(LL, 1);
        if (SignalConnection* sc = find_conn(r, ref)) {
            sc->disconnected = true;
            sc->enabled = false;
        }
        if (r && !key.empty()) {
            auto it = r->signalConnections.find(key);
            if (it != r->signalConnections.end()) {
                auto& v = it->second;
                for (auto vi = v.begin(); vi != v.end();) {
                    if (*vi == ref) vi = v.erase(vi);
                    else ++vi;
                }
            }
        }
        lua_pushboolean(LL, 0);
        lua_setfield(LL, 1, "Enabled");
        return 0;
    }, "Disconnect", 0, nullptr);
    lua_setfield(L, -2, "Disconnect");
    lua_pushcclosurek(L, [](lua_State* LL) -> int {
        Runtime* r = runtime_of(LL);
        if (!lua_istable(LL, 1)) return 0;
        lua_getfield(LL, 1, "ConnRef");
        int ref = (int)lua_tointeger(LL, -1);
        lua_pop(LL, 1);
        if (SignalConnection* sc = find_conn(r, ref)) { sc->enabled = true; sc->disconnected = false; }
        lua_pushboolean(LL, 1);
        lua_setfield(LL, 1, "Enabled");
        return 0;
    }, "Enable", 0, nullptr);
    lua_setfield(L, -2, "Enable");
    lua_pushcclosurek(L, [](lua_State* LL) -> int {
        Runtime* r = runtime_of(LL);
        if (!lua_istable(LL, 1)) return 0;
        lua_getfield(LL, 1, "ConnRef");
        int ref = (int)lua_tointeger(LL, -1);
        lua_pop(LL, 1);
        if (SignalConnection* sc = find_conn(r, ref)) sc->enabled = false;
        lua_pushboolean(LL, 0);
        lua_setfield(LL, 1, "Enabled");
        return 0;
    }, "Disable", 0, nullptr);
    lua_setfield(L, -2, "Disable");
    (void)rt;
}

static int l_getconnections(lua_State* L) {
    Runtime* rt = runtime_of(L);
    std::string key = get_signal_key(L, 1);
    lua_newtable(L);
    if (!rt || key.empty()) return 1;
    auto it = rt->signalConnections.find(key);
    if (it == rt->signalConnections.end()) return 1;
    int n = 0;
    std::vector<int> refs = it->second;
    for (int ref : refs) {
        SignalConnection* c = find_conn(rt, ref);
        if (!c || c->disconnected) continue;
        push_conn_table(L, rt, c);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

static int l_firesignal(lua_State* L) {
    Runtime* rt = runtime_of(L);
    std::string key = get_signal_key(L, 1);
    if (key.empty()) {
        InstanceRecord* rec = to_instance(L, 1);
        const char* nm = luaL_optstring(L, 2, "Changed");
        if (rec) key = std::to_string(rec->id) + ":" + nm;
    }
    int nargs = lua_gettop(L) - 1;
    if (nargs < 0) nargs = 0;
    invoke_signal(L, rt, key, 2, nargs);
    return 0;
}

static int l_replicatesignal(lua_State* L) {
    return l_firesignal(L);
}

void register_signals(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"getconnections", l_getconnections},
        {"firesignal", l_firesignal},
        {"replicatesignal", l_replicatesignal},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

} // namespace rbxexec
