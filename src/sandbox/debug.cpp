#include "internal.hpp"
#include "lstring.h"

namespace rbxexec {

static Closure* to_closure(lua_State* L, int idx, bool allowC) {
    if (!lua_isfunction(L, idx)) luaL_typeerror(L, idx, "function");
    Closure* c = closure_at(L, idx);
    if (!allowC && c->isC) luaL_argerror(L, idx, "Luau function expected");
    return c;
}

static void push_tvalue(lua_State* L, const TValue* v) {
    luaA_pushvalue(L, v);
}

static int l_debug_getproto(lua_State* L) {
    Closure* c = to_closure(L, 1, false);
    int idx = (int)luaL_checkinteger(L, 2);
    bool activated = lua_toboolean(L, 3) != 0;
    Proto* p = c->l.p;
    if (idx < 1 || idx > p->sizep) return luaL_error(L, "proto index out of bounds");
    Proto* child = p->p[idx - 1];
    if (activated) {
        // find existing closure with this proto from GC memory
        struct Ctx { Runtime* rt; Proto* target; Closure* found; } ctx{runtime_of(L), child, nullptr};
        lua_gc(L, LUA_GCSTOP, 0);
        luaM_visitgco(L, &ctx, [](void* vc, lua_Page*, GCObject* gco) -> bool {
            auto* c2 = (Ctx*)vc;
            if (gco && gco->gch.tt == LUA_TFUNCTION) {
                Closure* cl = (Closure*)gco;
                if (!cl->isC && cl->l.p == c2->target) { c2->found = cl; return true; }
            }
            return false;
        });
        lua_gc(L, LUA_GCRESTART, 0);
        if (!ctx.found) { lua_pushnil(L); return 1; }
        push_closure_value(L, ctx.found);
        return 1;
    }
    Closure* n = luaF_newLclosure(L, child->nups, c->env, child);
    push_closure_value(L, n);
    return 1;
}

static int l_debug_getprotos(lua_State* L) {
    Closure* c = to_closure(L, 1, false);
    Proto* p = c->l.p;
    lua_createtable(L, p->sizep, 0);
    for (int i = 0; i < p->sizep; i++) {
        Proto* child = p->p[i];
        Closure* n = luaF_newLclosure(L, child->nups, c->env, child);
        push_closure_value(L, n);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

static int l_debug_getconstant(lua_State* L) {
    Closure* c = to_closure(L, 1, false);
    int idx = (int)luaL_checkinteger(L, 2);
    Proto* p = c->l.p;
    if (idx < 1 || idx > p->sizek) { lua_pushnil(L); return 1; }
    push_tvalue(L, &p->k[idx - 1]);
    return 1;
}

static int l_debug_getconstants(lua_State* L) {
    Closure* c = to_closure(L, 1, false);
    Proto* p = c->l.p;
    lua_createtable(L, p->sizek, 0);
    for (int i = 0; i < p->sizek; i++) {
        push_tvalue(L, &p->k[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

static int l_debug_setconstant(lua_State* L) {
    Closure* c = to_closure(L, 1, false);
    int idx = (int)luaL_checkinteger(L, 2);
    Proto* p = c->l.p;
    if (idx < 1 || idx > p->sizek) return luaL_error(L, "constant index out of bounds");
    TValue* src = const_cast<TValue*>(luaA_toobject(L, 3));
    p->k[idx - 1] = *src;
    if (iscollectable(src)) luaC_barrierback(L, obj2gco(p), &p->gclist);
    return 0;
}

static const char* upvalue_name(Closure* c, int n) {
    if (c->isC) return "";
    Proto* p = c->l.p;
    if (n >= 1 && n <= p->sizeupvalues && p->upvalues && p->upvalues[n - 1]) {
        return getstr(p->upvalues[n - 1]);
    }
    return "";
}

static int l_debug_getupvalue(lua_State* L) {
    Closure* c = to_closure(L, 1, true);
    int n = (int)luaL_checkinteger(L, 2);
    if (n < 1 || n > c->nupvalues) return luaL_error(L, "upvalue index out of bounds");
    const char* name = upvalue_name(c, n);
    TValue* val = nullptr;
    if (c->isC) {
        val = &c->c.upvals[n - 1];
    } else {
        TValue* r = &c->l.uprefs[n - 1];
        val = ttisupval(r) ? upvalue(r)->v : r;
    }
    lua_pushstring(L, name);
    push_tvalue(L, val);
    return 2;
}

static int l_debug_getupvalues(lua_State* L) {
    Closure* c = to_closure(L, 1, true);
    lua_createtable(L, c->nupvalues, 0);
    for (int i = 0; i < c->nupvalues; i++) {
        TValue* val;
        if (c->isC) val = &c->c.upvals[i];
        else {
            TValue* r = &c->l.uprefs[i];
            val = ttisupval(r) ? upvalue(r)->v : r;
        }
        push_tvalue(L, val);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

static int l_debug_setupvalue(lua_State* L) {
    Closure* c = to_closure(L, 1, true);
    int n = (int)luaL_checkinteger(L, 2);
    if (n < 1 || n > c->nupvalues) return luaL_error(L, "upvalue index out of bounds");
    TValue* src = const_cast<TValue*>(luaA_toobject(L, 3));
    if (c->isC) {
        c->c.upvals[n - 1] = *src;
        if (iscollectable(src)) luaC_barrier(L, c, gcvalue(src));
    } else {
        TValue* r = &c->l.uprefs[n - 1];
        if (ttisupval(r)) {
            UpVal* uv = upvalue(r);
            *uv->v = *src;
            if (iscollectable(src)) luaC_barrier(L, uv, gcvalue(src));
        } else {
            *r = *src;
            if (iscollectable(src)) luaC_barrier(L, c, gcvalue(src));
        }
    }
    const char* name = upvalue_name(c, n);
    lua_pushstring(L, name);
    return 1;
}

static int l_debug_getstack(lua_State* L) {
    int level = (int)luaL_checkinteger(L, 1);
    int index = (int)luaL_checkinteger(L, 2);
    CallInfo* ci = L->ci;
    for (int i = 0; i < level && ci != &L->base_ci; i++) ci = ci->previous;
    StkId base = ci->func + 1;
    StkId slot = base + (index - 1);
    if (slot >= ci->top || slot >= L->top) { lua_pushnil(L); return 1; }
    push_tvalue(L, slot);
    return 1;
}

static int l_debug_setstack(lua_State* L) {
    int level = (int)luaL_checkinteger(L, 1);
    int index = (int)luaL_checkinteger(L, 2);
    CallInfo* ci = L->ci;
    for (int i = 0; i < level && ci != &L->base_ci; i++) ci = ci->previous;
    StkId base = ci->func + 1;
    StkId slot = base + (index - 1);
    if (slot >= ci->top || slot >= L->top) return 0;
    TValue* src = const_cast<TValue*>(luaA_toobject(L, 3));
    *slot = *src;
    if (iscollectable(src)) luaC_barrier(L, ci->func, gcvalue(src));
    return 0;
}

void register_debug(lua_State* L, Runtime*) {
    // ensure debug table exists
    lua_getglobal(L, "debug");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setglobal(L, "debug");
    }
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"getproto", l_debug_getproto},
        {"getprotos", l_debug_getprotos},
        {"getconstant", l_debug_getconstant},
        {"getconstants", l_debug_getconstants},
        {"setconstant", l_debug_setconstant},
        {"getupvalue", l_debug_getupvalue},
        {"getupvalues", l_debug_getupvalues},
        {"setupvalue", l_debug_setupvalue},
        {"getstack", l_debug_getstack},
        {"setstack", l_debug_setstack},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setfield(L, -2, e.n);
    }
    lua_pop(L, 1);
}

}
