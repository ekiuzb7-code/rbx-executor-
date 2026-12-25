#include "internal.hpp"
#include <unordered_map>
#include <vector>
#include <cstring>

namespace rbxexec {

struct HookRecord {
    Closure* target = nullptr;
    Closure* originalCopy = nullptr;
    Closure* hookFn = nullptr;
    Closure* wrapper = nullptr;
    bool isC = false;

    Proto* origProto = nullptr;
    LuaTable* origEnv = nullptr;
    int origNups = 0;
    std::vector<TValue> origUprefs;

    lua_CFunction origCFn = nullptr;
    lua_Continuation origCont = nullptr;
    TString* origDebugname = nullptr;
    std::vector<TValue> origCUpvals;
};

static std::unordered_map<lua_State*, std::vector<HookRecord*>>& hook_store() {
    static std::unordered_map<lua_State*, std::vector<HookRecord*>> m;
    return m;
}

static int c_newcclosure_dispatch(lua_State* L) {
    int nargs = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));
    for (int i = 1; i <= nargs; i++) lua_pushvalue(L, i);
    lua_call(L, nargs, LUA_MULTRET);
    return lua_gettop(L) - nargs;
}

static int c_hook_dispatcher(lua_State* L) {
    Closure* self = curr_func(L);
    auto it = hook_store().find(lua_mainthread(L));
    HookRecord* rec = nullptr;
    if (it != hook_store().end()) {
        for (HookRecord* r : it->second) {
            if (r->target == self) { rec = r; break; }
        }
    }
    if (!rec) {
        luaL_error(L, "hook dispatcher: record missing");
        return 0;
    }
    int nargs = lua_gettop(L);
    push_closure_value(L, rec->hookFn);
    lua_insert(L, 1);
    lua_call(L, nargs, LUA_MULTRET);
    return lua_gettop(L);
}

static int compile_chunk_on(lua_State* L, const char* src, size_t len, int envIdx, const char* name) {
    size_t sz = 0;
    char* bc = luau_compile(src, len, nullptr, &sz);
    if (!bc) return -1;
    int res = luau_load(L, name, bc, sz, envIdx);
    free(bc);
    return res;
}

static bool make_wrapper(lua_State* L, Closure* hookFn, Closure*& outWrapper) {
    const char* src = "return function(...) return __HOOK(...) end";
    int top = lua_gettop(L);
    if (compile_chunk_on(L, src, strlen(src), 0, "=hookwrapper") != 0) {
        lua_settop(L, top);
        return false;
    }
    if (lua_pcall(L, 0, 1, 0) != 0) {
        lua_settop(L, top);
        return false;
    }
    Closure* inner = clvalue(luaA_toobject(L, -1));
    mark_executor_proto(inner->l.p);
    lua_newtable(L);
    lua_pushstring(L, "__HOOK");
    push_closure_value(L, hookFn);
    lua_rawset(L, -3);
    LuaTable* env = hvalue(luaA_toobject(L, -1));
    inner->env = env;
    outWrapper = inner;
    lua_settop(L, top);
    return true;
}

static Closure* clone_lclosure(lua_State* L, Closure* src) {
    Closure* dst = luaF_newLclosure(L, src->nupvalues, src->env, src->l.p);
    for (int i = 0; i < src->nupvalues; i++) dst->l.uprefs[i] = src->l.uprefs[i];
    return dst;
}

static Closure* clone_cclosure(lua_State* L, Closure* src) {
    Closure* dst = luaF_newCclosure(L, src->nupvalues, src->env);
    dst->c.f = src->c.f;
    dst->c.cont = src->c.cont;
    dst->c.debugname = src->c.debugname;
    for (int i = 0; i < src->nupvalues; i++) dst->c.upvals[i] = src->c.upvals[i];
    return dst;
}

static Closure* clone_closure_obj(lua_State* L, Closure* src) {
    return src->isC ? clone_cclosure(L, src) : clone_lclosure(L, src);
}

static int hookfunction_core(lua_State* L, Closure* target, Closure* hook) {
    HookRecord* rec = new HookRecord();
    rec->target = target;
    rec->hookFn = hook;
    rec->isC = target->isC != 0;

    Closure* originalCopy = clone_closure_obj(L, target);
    rec->originalCopy = originalCopy;

    if (target->isC) {
        rec->origCFn = target->c.f;
        rec->origCont = target->c.cont;
        rec->origDebugname = target->c.debugname;
        rec->origCUpvals.resize(target->nupvalues);
        for (int i = 0; i < target->nupvalues; i++) rec->origCUpvals[i] = target->c.upvals[i];
        target->c.f = c_hook_dispatcher;
    } else {
        rec->origProto = target->l.p;
        rec->origEnv = target->env;
        rec->origNups = target->nupvalues;
        rec->origUprefs.resize(target->nupvalues);
        for (int i = 0; i < target->nupvalues; i++) rec->origUprefs[i] = target->l.uprefs[i];

        Closure* wrapper = nullptr;
        if (make_wrapper(L, hook, wrapper)) {
            rec->wrapper = wrapper;
            target->l.p = wrapper->l.p;
            target->env = wrapper->env;
            target->nupvalues = 0;
        }
    }
    hook_store()[lua_mainthread(L)].push_back(rec);
    push_closure_value(L, originalCopy);
    return 1;
}

static int l_hookfunction(lua_State* L) {
    if (!lua_isfunction(L, 1)) luaL_typeerror(L, 1, "function");
    if (!lua_isfunction(L, 2)) luaL_typeerror(L, 2, "function");
    Closure* target = closure_at(L, 1);
    Closure* hook = closure_at(L, 2);
    return hookfunction_core(L, target, hook);
}

static int l_restorefunction(lua_State* L) {
    if (!lua_isfunction(L, 1)) luaL_typeerror(L, 1, "function");
    Closure* f = closure_at(L, 1);
    auto it = hook_store().find(lua_mainthread(L));
    if (it == hook_store().end()) return 0;
    auto& vec = it->second;
    Closure* target = nullptr;
    for (HookRecord* r : vec) {
        if (r->target == f || r->originalCopy == f) { target = r->target; break; }
    }
    if (!target) return 0;
    HookRecord* first = nullptr;
    for (HookRecord* r : vec) {
        if (r->target == target) { first = r; break; }
    }
    if (first) {
        if (first->isC) {
            target->c.f = first->origCFn;
            target->c.cont = first->origCont;
            target->c.debugname = first->origDebugname;
            for (size_t i = 0; i < first->origCUpvals.size(); i++) target->c.upvals[i] = first->origCUpvals[i];
        } else {
            target->l.p = first->origProto;
            target->env = first->origEnv;
            target->nupvalues = first->origNups;
            for (int i = 0; i < first->origNups; i++) target->l.uprefs[i] = first->origUprefs[i];
        }
    }
    for (size_t i = 0; i < vec.size(); ) {
        if (vec[i]->target == target) {
            delete vec[i];
            vec.erase(vec.begin() + i);
        } else {
            i++;
        }
    }
    return 0;
}

static int l_clonefunction(lua_State* L) {
    if (!lua_isfunction(L, 1)) luaL_typeerror(L, 1, "function");
    Closure* src = closure_at(L, 1);
    Closure* dst = clone_closure_obj(L, src);
    push_closure_value(L, dst);
    return 1;
}

static int l_newcclosure(lua_State* L) {
    if (!lua_isfunction(L, 1)) luaL_typeerror(L, 1, "function");
    lua_pushvalue(L, 1);
    lua_pushcclosurek(L, c_newcclosure_dispatch, "newcclosure", 1, nullptr);
    return 1;
}

static int l_checkcaller(lua_State* L) {
    int id = get_identity(L);
    lua_pushboolean(L, id >= 7 ? 1 : 0);
    return 1;
}

static int l_iscclosure(lua_State* L) {
    if (!lua_isfunction(L, 1)) { lua_pushboolean(L, 0); return 1; }
    Closure* c = closure_at(L, 1);
    lua_pushboolean(L, c->isC ? 1 : 0);
    return 1;
}

static int l_islclosure(lua_State* L) {
    if (!lua_isfunction(L, 1)) { lua_pushboolean(L, 0); return 1; }
    Closure* c = closure_at(L, 1);
    lua_pushboolean(L, c->isC ? 0 : 1);
    return 1;
}

static int l_isexecutorclosure(lua_State* L) {
    if (!lua_isfunction(L, 1)) { lua_pushboolean(L, 0); return 1; }
    Closure* c = closure_at(L, 1);
    lua_pushboolean(L, is_executor_closure(c) ? 1 : 0);
    return 1;
}

static int l_getfunctionhash(lua_State* L) {
    if (!lua_isfunction(L, 1)) luaL_typeerror(L, 1, "function");
    Closure* c = closure_at(L, 1);
    std::string h = closure_hash(c);
    lua_pushlstring(L, h.c_str(), h.size());
    return 1;
}

static int l_loadstring(lua_State* L) {
    Runtime* rt = runtime_of(L);
    const char* src = luaL_checkstring(L, 1);
    size_t len = strlen(src);
    lua_rawgeti(L, LUA_REGISTRYINDEX, rt->globalsRef);
    int envIdx = lua_gettop(L);
    size_t sz = 0;
    char* bc = luau_compile(src, len, nullptr, &sz);
    if (!bc) {
        lua_pushnil(L);
        lua_pushstring(L, "failed to compile");
        return 2;
    }
    int res = luau_load(L, "loadstring", bc, sz, envIdx);
    free(bc);
    if (res != 0) {
        lua_pushnil(L);
        lua_insert(L, -2);
        return 2;
    }
    Closure* cl = clvalue(luaA_toobject(L, -1));
    mark_executor_proto(cl->l.p);
    lua_remove(L, envIdx);
    return 1;
}

static int l_hookmetamethod(lua_State* L) {
    const char* name = luaL_checkstring(L, 2);
    if (!lua_isfunction(L, 3)) luaL_typeerror(L, 3, "function");
    if (!lua_getmetatable(L, 1)) {
        luaL_error(L, "hookmetamethod: object has no metatable");
        return 0;
    }
    int mtIdx = lua_gettop(L);
    lua_getfield(L, mtIdx, name);
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 2);
        luaL_error(L, "hookmetamethod: metamethod '%s' not found", name);
        return 0;
    }
    int origIdx = lua_gettop(L);
    Closure* orig = closure_at(L, origIdx);
    Closure* hook = closure_at(L, 3);
    hookfunction_core(L, orig, hook); // pushes originalCopy
    // stack: [obj,name,hook,mt,orig,originalCopy]
    lua_pushvalue(L, 2);   // name
    lua_pushvalue(L, origIdx); // orig (now mutated wrapper)
    lua_rawset(L, mtIdx);
    // pop mt and orig, keep originalCopy
    lua_remove(L, origIdx);
    lua_remove(L, mtIdx);
    return 1;
}

void register_closures(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"hookfunction", l_hookfunction},
        {"restorefunction", l_restorefunction},
        {"clonefunction", l_clonefunction},
        {"newcclosure", l_newcclosure},
        {"checkcaller", l_checkcaller},
        {"iscclosure", l_iscclosure},
        {"islclosure", l_islclosure},
        {"isexecutorclosure", l_isexecutorclosure},
        {"getfunctionhash", l_getfunctionhash},
        {"loadstring", l_loadstring},
        {"hookmetamethod", l_hookmetamethod},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

}
