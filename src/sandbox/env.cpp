#include "internal.hpp"
#include <unordered_set>

namespace rbxexec {

struct GcCollectCtx {
    Runtime* rt;
    bool includeTables;
    std::vector<int> refs;
    int limit;
};

static std::unordered_set<GCObject*>& dead_set() {
    static std::unordered_set<GCObject*> s;
    return s;
}

static bool gc_visitor(void* vctx, lua_Page* page, GCObject* gco) {
    (void)page;
    GcCollectCtx* ctx = (GcCollectCtx*)vctx;
    if (!gco) return false;
    int tt = gco->gch.tt;
    lua_State* L = ctx->rt->L;
    if (isdead(L->global, gco)) return false;
    if (tt == LUA_TFUNCTION || tt == LUA_TUSERDATA || (ctx->includeTables && tt == LUA_TTABLE)) {
        TValue tv;
        tv.value.gc = gco;
        tv.tt = tt;
        tv.extra[0] = 0;
        // push value onto main state stack then ref it
        luaC_threadbarrier(L);
        luaA_pushvalue(L, &tv);
        int r = lua_ref(L, -1);
        lua_pop(L, 1);
        ctx->refs.push_back(r);
        if (ctx->limit > 0 && (int)ctx->refs.size() >= ctx->limit) return true;
    }
    return false;
}

static int push_ref_array(lua_State* L, const std::vector<int>& refs) {
    lua_createtable(L, (int)refs.size(), 0);
    for (size_t i = 0; i < refs.size(); i++) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, refs[i]);
        lua_rawseti(L, -2, (int)i + 1);
        lua_unref(L, refs[i]);
    }
    return 1;
}

static int l_getgc(lua_State* L) {
    Runtime* rt = runtime_of(L);
    bool includeTables = lua_toboolean(L, 1) != 0;
    GcCollectCtx ctx{rt, includeTables, {}, 0};
    lua_gc(L, LUA_GCSTOP, 0);
    luaM_visitgco(L, &ctx, gc_visitor);
    lua_gc(L, LUA_GCRESTART, 0);
    return push_ref_array(L, ctx.refs);
}

// getreg returns the registry table
static int l_getreg(lua_State* L) {
    lua_pushvalue(L, LUA_REGISTRYINDEX);
    return 1;
}

static int l_getgenv(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (rt && rt->gameenvRef != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, rt->gameenvRef);
        return 1;
    }
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    return 1;
}

static int l_getrenv(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (rt && rt->gameenvRef != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, rt->gameenvRef);
        return 1;
    }
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    return 1;
}

static bool table_get_field(lua_State* L, int tblIdx, const char* name) {
    tblIdx = lua_absindex(L, tblIdx);
    lua_getfield(L, tblIdx, name);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); return false; }
    return true;
}

static bool value_equals(lua_State* L, int a, int b) {
    // raw equality using lua_rawequal
    return lua_rawequal(L, a, b) != 0;
}

struct FuncOpts {
    bool filterName = false;
    std::string name;
    bool ignoreExecutor = true;
    bool filterHash = false;
    std::string hash;
    bool filterConstants = false;
    bool filterUpvalues = false;
    int constantsRef = LUA_NOREF;
    int upvaluesRef = LUA_NOREF;
};

static bool check_closure_constants(lua_State* L, Closure* c, int arrIdx) {
    if (c->isC) return false;
    Proto* p = c->l.p;
    arrIdx = lua_absindex(L, arrIdx);
    int n = (int)lua_objlen(L, arrIdx);
    if (n != p->sizek) return false;
    for (int i = 0; i < n; i++) {
        lua_rawgeti(L, arrIdx, i + 1);
        TValue* kv = &p->k[i];
        TValue lv;
        lv.tt = lua_type(L, -1);
        if (lv.tt == LUA_TNUMBER) lv.value.n = lua_tonumber(L, -1);
        else if (lv.tt == LUA_TBOOLEAN) lv.value.b = lua_toboolean(L, -1) ? 1 : 0;
        else if (lv.tt == LUA_TSTRING) lv.value.gc = (GCObject*)tsvalue(luaA_toobject(L, -1));
        else lv.value.gc = nullptr;
        bool eq = true;
        if (lv.tt != kv->tt) eq = false;
        else if (lv.tt == LUA_TNUMBER) eq = (lv.value.n == kv->value.n);
        else if (lv.tt == LUA_TBOOLEAN) eq = (lv.value.b == kv->value.b);
        else if (lv.tt == LUA_TSTRING && lv.value.gc && kv->value.gc) {
            TString* s1 = (TString*)lv.value.gc;
            TString* s2 = tsvalue(kv);
            eq = (s1->len == s2->len && memcmp(getstr(s1), getstr(s2), s1->len) == 0);
        }
        lua_pop(L, 1);
        if (!eq) return false;
    }
    return true;
}

static bool check_closure_upvalues(lua_State* L, Closure* c, int arrIdx) {
    arrIdx = lua_absindex(L, arrIdx);
    int n = (int)lua_objlen(L, arrIdx);
    if (n != c->nupvalues) return false;
    for (int i = 0; i < n; i++) {
        lua_rawgeti(L, arrIdx, i + 1);
        bool match = false;
        if (c->isC) {
            // compare by raw value
            TValue* uv = &c->c.upvals[i];
            if (uv->tt != lua_type(L, -1)) match = false;
            else if (ttisnumber(uv)) match = (uv->value.n == lua_tonumber(L, -1));
            else if (ttisboolean(uv)) match = ((uv->value.b != 0) == (lua_toboolean(L, -1) != 0));
            else if (ttisstring(uv)) {
                size_t len = 0;
                const char* s = lua_tolstring(L, -1, &len);
                match = (s && (size_t)tsvalue(uv)->len == len && memcmp(getstr(tsvalue(uv)), s, len) == 0);
            }
        } else {
            match = lua_rawequal(L, -1, lua_upvalueindex(i + 1)) != 0;
        }
        lua_pop(L, 1);
        if (!match) return false;
    }
    return true;
}

struct FilterCtx {
    Runtime* rt;
    bool wantFunction = false;
    bool wantTable = false;
    bool wantUserdata = false;
    FuncOpts fopts;
    int tableOptsRef = LUA_NOREF;
    int limit = 0;
    std::vector<int> refs;
};

static std::string closure_name(Closure* c) {
    if (c->isC) return c->c.debugname ? std::string(getstr(c->c.debugname)) : std::string();
    if (c->l.p && c->l.p->debugname) return std::string(getstr(c->l.p->debugname));
    return "";
}

static bool match_function_filter(lua_State* L, FilterCtx* ctx, Closure* c) {
    if (ctx->fopts.ignoreExecutor && is_executor_closure(c)) return false;
    if (ctx->fopts.filterName && closure_name(c) != ctx->fopts.name) return false;
    if (ctx->fopts.filterHash && closure_hash(c) != ctx->fopts.hash) return false;
    if (ctx->fopts.filterConstants) {
        if (c->isC) return false;
        if (!check_closure_constants(L, c, ctx->fopts.constantsRef)) return false;
    }
    if (ctx->fopts.filterUpvalues) {
        if (c->isC) return false;
        if (!check_closure_upvalues(L, c, ctx->fopts.upvaluesRef)) return false;
    }
    return true;
}

static bool match_table_filter(lua_State* L, FilterCtx* ctx, LuaTable* t) {
    if (ctx->tableOptsRef == LUA_NOREF) return true;
    int opts = ctx->tableOptsRef;
    lua_rawgeti(L, LUA_REGISTRYINDEX, opts);
    int top = lua_gettop(L);

    // Keys
    lua_getfield(L, top, "Keys");
    if (lua_istable(L, -1)) {
        int keysTbl = lua_gettop(L);
        int n = (int)lua_objlen(L, keysTbl);
        for (int i = 1; i <= n; i++) {
            lua_rawgeti(L, keysTbl, i);
            const TValue* key = luaA_toobject(L, -1);
            const TValue* v = luaH_get(t, key);
            bool isNil = v == luaO_nilobject || ttisnil(v);
            lua_pop(L, 1);
            if (isNil) { lua_settop(L, top - 1); return false; }
        }
    }
    lua_pop(L, 1);

    // Values
    lua_getfield(L, top, "Values");
    if (lua_istable(L, -1)) {
        int valsTbl = lua_gettop(L);
        int n = (int)lua_objlen(L, valsTbl);
        std::vector<int> need;
        for (int i = 1; i <= n; i++) {
            lua_rawgeti(L, valsTbl, i);
            need.push_back(lua_ref(L, -1));
            lua_pop(L, 1);
        }
        // iterate table
        lua_pushnil(L);
        int foundMask = 0;
        while (lua_next(L, -2) != 0) {
            for (size_t k = 0; k < need.size(); k++) {
                lua_rawgeti(L, LUA_REGISTRYINDEX, need[k]);
                if (lua_rawequal(L, -1, -2)) foundMask |= (1 << k);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        for (int r : need) lua_unref(L, r);
        int full = (need.size() >= 31) ? 0x7FFFFFFF : ((1 << need.size()) - 1);
        if ((foundMask & full) != full) { lua_settop(L, top - 1); return false; }
    }
    lua_pop(L, 1);

    // KeyValuePairs
    lua_getfield(L, top, "KeyValuePairs");
    if (lua_istable(L, -1)) {
        int kvTbl = lua_gettop(L);
        lua_pushnil(L);
        while (lua_next(L, kvTbl) != 0) {
            // key at -2, value at -1
            const TValue* key = luaA_toobject(L, -2);
            const TValue* tv = luaH_get(t, key);
            if (tv == luaO_nilobject || ttisnil(tv)) { lua_settop(L, top - 1); return false; }
            if (!luaO_rawequalObj(tv, luaA_toobject(L, -1))) { lua_settop(L, top - 1); return false; }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    // Metatable (raw)
    lua_getfield(L, top, "Metatable");
    if (!lua_isnil(L, -1)) {
        if (!t->metatable) { lua_settop(L, top - 1); return false; }
        TValue mtv;
        mtv.tt = LUA_TTABLE;
        mtv.value.gc = (GCObject*)t->metatable;
        if (!luaO_rawequalObj(&mtv, luaA_toobject(L, -1))) { lua_settop(L, top - 1); return false; }
    }
    lua_pop(L, 1);

    lua_settop(L, top - 1);
    return true;
}

static bool filter_visitor(void* vctx, lua_Page* page, GCObject* gco) {
    (void)page;
    FilterCtx* ctx = (FilterCtx*)vctx;
    if (!gco) return false;
    lua_State* L = ctx->rt->L;
    if (isdead(L->global, gco)) return false;
    int tt = gco->gch.tt;
    bool match = false;
    if (tt == LUA_TFUNCTION && ctx->wantFunction) {
        match = match_function_filter(L, ctx, (Closure*)gco);
    } else if (tt == LUA_TTABLE && ctx->wantTable) {
        match = match_table_filter(L, ctx, (LuaTable*)gco);
    } else if (tt == LUA_TUSERDATA && ctx->wantUserdata) {
        match = false;
    }
    if (match) {
        luaC_threadbarrier(L);
        push_gcobject(L, gco, tt);
        int r = lua_ref(L, -1);
        lua_pop(L, 1);
        ctx->refs.push_back(r);
        if (ctx->limit > 0 && (int)ctx->refs.size() >= ctx->limit) return true;
    }
    return false;
}

static int l_filtergc(lua_State* L) {
    Runtime* rt = runtime_of(L);
    const char* type = luaL_checkstring(L, 1);
    bool returnOne = false;
    if (!lua_istable(L, 2) && !lua_isnil(L, 2)) {
        luaL_typeerror(L, 2, "table or nil");
    }
    if (lua_gettop(L) >= 3 && lua_isboolean(L, 3)) returnOne = lua_toboolean(L, 3) != 0;

    FilterCtx ctx;
    ctx.rt = rt;
    ctx.limit = returnOne ? 1 : 0;
    FilterCtx* c = &ctx;

    if (strcmp(type, "function") == 0) {
        ctx.wantFunction = true;
        if (lua_istable(L, 2)) {
            lua_pushvalue(L, 2);
            int opts = lua_gettop(L);
            if (table_get_field(L, opts, "Name") && lua_isstring(L, -1)) {
                ctx.fopts.filterName = true;
                ctx.fopts.name = lua_tostring(L, -1);
            }
            lua_pop(L, 1);
            if (table_get_field(L, opts, "IgnoreExecutor")) {
                ctx.fopts.ignoreExecutor = lua_toboolean(L, -1) != 0;
            }
            lua_pop(L, 1);
            if (table_get_field(L, opts, "Hash") && lua_isstring(L, -1)) {
                ctx.fopts.filterHash = true;
                ctx.fopts.hash = lua_tostring(L, -1);
            }
            lua_pop(L, 1);
            if (table_get_field(L, opts, "Constants") && lua_istable(L, -1)) {
                ctx.fopts.filterConstants = true;
                ctx.fopts.constantsRef = lua_ref(L, -1);
            }
            lua_pop(L, 1);
            if (table_get_field(L, opts, "Upvalues") && lua_istable(L, -1)) {
                ctx.fopts.filterUpvalues = true;
                ctx.fopts.upvaluesRef = lua_ref(L, -1);
            }
            lua_pop(L, 1);
            lua_pop(L, 1);
        }
    } else if (strcmp(type, "table") == 0) {
        ctx.wantTable = true;
        if (lua_istable(L, 2)) {
            lua_pushvalue(L, 2);
            ctx.tableOptsRef = lua_ref(L, -1);
            lua_pop(L, 1);
        }
    } else if (strcmp(type, "userdata") == 0) {
        ctx.wantUserdata = true;
    } else {
        luaL_argerror(L, 1, "invalid type, expected 'function', 'table', or 'userdata'");
    }

    lua_gc(L, LUA_GCSTOP, 0);
    luaM_visitgco(L, &ctx, filter_visitor);
    lua_gc(L, LUA_GCRESTART, 0);

    if (ctx.fopts.constantsRef != LUA_NOREF) lua_unref(L, ctx.fopts.constantsRef);
    if (ctx.fopts.upvaluesRef != LUA_NOREF) lua_unref(L, ctx.fopts.upvaluesRef);
    if (ctx.tableOptsRef != LUA_NOREF) lua_unref(L, ctx.tableOptsRef);

    if (returnOne) {
        if (ctx.refs.empty()) { lua_pushnil(L); return 1; }
        lua_rawgeti(L, LUA_REGISTRYINDEX, ctx.refs[0]);
        lua_unref(L, ctx.refs[0]);
        return 1;
    }
    return push_ref_array(L, ctx.refs);
}

void register_env(lua_State* L, Runtime*) {
    lua_pushcclosurek(L, l_getgc, "getgc", 0, nullptr);
    lua_setglobal(L, "getgc");
    lua_pushcclosurek(L, l_getreg, "getreg", 0, nullptr);
    lua_setglobal(L, "getreg");
    lua_pushcclosurek(L, l_getgenv, "getgenv", 0, nullptr);
    lua_setglobal(L, "getgenv");
    lua_pushcclosurek(L, l_getrenv, "getrenv", 0, nullptr);
    lua_setglobal(L, "getrenv");
    lua_pushcclosurek(L, l_filtergc, "filtergc", 0, nullptr);
    lua_setglobal(L, "filtergc");
}

}
