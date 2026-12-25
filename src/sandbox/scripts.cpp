#include "internal.hpp"

namespace rbxexec {

static InstanceRecord* script_from_arg(lua_State* L, int idx) {
    InstanceRecord* rec = to_instance(L, idx);
    if (!rec) return nullptr;
    if (!instance_is_a(rec, "BaseScript") && !instance_is_a(rec, "ModuleScript")) return nullptr;
    return rec;
}

static bool is_script_class(InstanceRecord* rec) {
    return rec && (rec->className == "Script" || rec->className == "LocalScript" ||
                   rec->className == "ModuleScript");
}

static std::string script_source(InstanceRecord* rec) {
    if (!rec) return "";
    auto it = rec->props.find("Source");
    if (it != rec->props.end()) return it->second;
    it = rec->props.find("__source");
    if (it != rec->props.end()) return it->second;
    return "";
}

static int l_getscriptbytecode(lua_State* L) {
    InstanceRecord* rec = script_from_arg(L, 1);
    if (!rec) { lua_pushnil(L); return 1; }
    std::string src = script_source(rec);
    size_t sz = 0;
    char* bc = luau_compile(src.c_str(), src.size(), nullptr, &sz);
    if (!bc) { lua_pushstring(L, ""); return 1; }
    lua_pushlstring(L, bc, sz);
    free(bc);
    return 1;
}

static int l_getscriptclosure(lua_State* L) {
    InstanceRecord* rec = script_from_arg(L, 1);
    if (!rec) { lua_pushnil(L); return 1; }
    Runtime* rt = runtime_of(L);
    std::string src = script_source(rec);
    size_t sz = 0;
    char* bc = luau_compile(src.c_str(), src.size(), nullptr, &sz);
    if (!bc) { lua_pushnil(L); return 1; }
    lua_rawgeti(L, LUA_REGISTRYINDEX, rt ? rt->globalsRef : 0);
    int envIdx = lua_gettop(L);
    int res = luau_load(L, rec->name.c_str(), bc, sz, envIdx);
    free(bc);
    lua_remove(L, envIdx);
    if (res != 0) {
        lua_pop(L, 1);
        lua_pushnil(L);
    }
    return 1;
}

static int l_getscripthash(lua_State* L) {
    InstanceRecord* rec = script_from_arg(L, 1);
    if (!rec) { lua_pushnil(L); return 1; }
    std::string src = script_source(rec);
    size_t sz = 0;
    char* bc = luau_compile(src.c_str(), src.size(), nullptr, &sz);
    if (!bc) { lua_pushnil(L); return 1; }
    std::string data(bc, sz);
    free(bc);
    lua_pushstring(L, sha384hex(data).c_str());
    return 1;
}

static void collect_scripts(lua_State* L, Runtime* rt, int mode) {
    lua_newtable(L);
    int n = 0;
    if (!rt) return;
    for (auto& up : rt->instances) {
        InstanceRecord* r = up.get();
        if (!r || r->destroyed || !is_script_class(r)) continue;
        if (mode == 2 && r->className != "ModuleScript") continue;
        push_instance(L, r);
        lua_rawseti(L, -2, ++n);
    }
}

static int l_getscripts(lua_State* L) { collect_scripts(L, runtime_of(L), 0); return 1; }
static int l_getrunningscripts(lua_State* L) { collect_scripts(L, runtime_of(L), 0); return 1; }
static int l_getloadedmodules(lua_State* L) { collect_scripts(L, runtime_of(L), 2); return 1; }

static int l_getsenv(lua_State* L) {
    InstanceRecord* rec = script_from_arg(L, 1);
    if (!rec) { lua_pushnil(L); return 1; }
    auto it = rec->propRefs.find("__env");
    if (it != rec->propRefs.end()) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, it->second);
        return 1;
    }
    Runtime* rt = runtime_of(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, rt ? rt->globalsRef : 0);
    return 1;
}

static int l_getcallingscript(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (!rt) { lua_pushnil(L); return 1; }
    auto it = rt->threadContexts.find(L);
    if (it != rt->threadContexts.end()) {
        InstanceRecord* found = nullptr;
        for (auto& up : rt->instances) {
            InstanceRecord* r = up.get();
            if (r && !r->destroyed && is_script_class(r) && (int)r->id == it->second) {
                found = r;
                break;
            }
        }
        if (found) { push_instance(L, found); return 1; }
    }
    lua_pushnil(L);
    return 1;
}

static int l_getscriptfromthread(lua_State* L) {
    Runtime* rt = runtime_of(L);
    lua_State* target = lua_tothread(L, 1);
    if (!rt || !target) { lua_pushnil(L); return 1; }
    auto it = rt->threadContexts.find(target);
    if (it != rt->threadContexts.end()) {
        for (auto& up : rt->instances) {
            InstanceRecord* r = up.get();
            if (r && !r->destroyed && is_script_class(r) && (int)r->id == it->second) {
                push_instance(L, r);
                return 1;
            }
        }
    }
    lua_pushnil(L);
    return 1;
}

void register_scripts(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"getscriptbytecode", l_getscriptbytecode},
        {"getscriptclosure", l_getscriptclosure},
        {"getscripthash", l_getscripthash},
        {"getscripts", l_getscripts},
        {"getrunningscripts", l_getrunningscripts},
        {"getloadedmodules", l_getloadedmodules},
        {"getsenv", l_getsenv},
        {"getcallingscript", l_getcallingscript},
        {"getscriptfromthread", l_getscriptfromthread},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

} // namespace rbxexec
