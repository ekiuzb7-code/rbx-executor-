#include "internal.hpp"
#include <cstring>
#include <unordered_map>

namespace rbxexec {

struct DrawingCtx {
    Runtime* rt;
};

static Runtime*& drawing_rt_global() {
    static Runtime* rt = nullptr;
    return rt;
}

static DrawingRecord* as_drawing(lua_State* L, int idx) {
    if (lua_userdatatag(L, idx) != kDrawingTag) return nullptr;
    void* payload = lua_touserdata(L, idx);
    if (!payload) return nullptr;
    DrawingRecord* rec = nullptr;
    memcpy(&rec, payload, sizeof(rec));
    if (!rec || !rec->alive) return nullptr;
    return rec;
}

static int l_drawing_new(lua_State* L) {
    Runtime* rt = runtime_of(L);
    const char* kind = luaL_checkstring(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    int propsRef = lua_ref(L, -1);
    auto rec = std::make_unique<DrawingRecord>();
    rec->props_ref = propsRef;
    rec->alive = true;
    rec->kind = kind;
    DrawingRecord* raw = rec.get();
    rt->drawings.push_back(std::move(rec));

    // create userdata with embedded pointer to record
    void* mem = lua_newuserdatatagged(L, sizeof(DrawingRecord*), kDrawingTag);
    memcpy(mem, &raw, sizeof(raw));
    // set metatable with __index/__newindex
    lua_pushstring(L, "DrawingMeta");
    lua_rawget(L, LUA_REGISTRYINDEX);
    if (lua_istable(L, -1)) {
        lua_setmetatable(L, -2);
    } else {
        lua_pop(L, 1);
    }
    lua_remove(L, -2); // remove props table (already stored by ref)
    return 1;
}

static int l_renderobj_index(lua_State* L) {
    DrawingRecord* rec = as_drawing(L, 1);
    if (!rec) luaL_error(L, "invalid Drawing object");
    lua_rawgeti(L, LUA_REGISTRYINDEX, rec->props_ref);
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    return 1;
}

static int l_renderobj_newindex(lua_State* L) {
    DrawingRecord* rec = as_drawing(L, 1);
    if (!rec) luaL_error(L, "invalid Drawing object");
    lua_rawgeti(L, LUA_REGISTRYINDEX, rec->props_ref);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, 3);
    lua_rawset(L, -3);
    return 0;
}

static int l_renderobj_tostring(lua_State* L) {
    DrawingRecord* rec = as_drawing(L, 1);
    if (!rec) lua_pushstring(L, "Drawing(invalid)");
    else lua_pushfstring(L, "Drawing(%s)", rec->kind.c_str());
    return 1;
}

static int l_isrenderobj(lua_State* L) {
    lua_pushboolean(L, as_drawing(L, 1) != nullptr);
    return 1;
}

static int l_cleardrawcache(lua_State* L) {
    Runtime* rt = runtime_of(L);
    for (auto& rec : rt->drawings) {
        if (rec && rec->alive) {
            rec->alive = false;
            if (rec->props_ref != LUA_NOREF) {
                lua_unref(L, rec->props_ref);
                rec->props_ref = LUA_NOREF;
            }
        }
    }
    rt->drawings.clear();
    return 0;
}

static int l_getrenderproperty(lua_State* L) {
    DrawingRecord* rec = as_drawing(L, 1);
    if (!rec) luaL_error(L, "invalid Drawing object");
    lua_rawgeti(L, LUA_REGISTRYINDEX, rec->props_ref);
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    return 1;
}

static int l_setrenderproperty(lua_State* L) {
    DrawingRecord* rec = as_drawing(L, 1);
    if (!rec) luaL_error(L, "invalid Drawing object");
    lua_rawgeti(L, LUA_REGISTRYINDEX, rec->props_ref);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, 3);
    lua_rawset(L, -3);
    return 0;
}

static int l_drawing_destroy(lua_State* L) {
    DrawingRecord* rec = as_drawing(L, 1);
    if (rec) {
        rec->alive = false;
        if (rec->props_ref != LUA_NOREF) {
            lua_unref(L, rec->props_ref);
            rec->props_ref = LUA_NOREF;
        }
    }
    return 0;
}

static void register_drawing_meta(lua_State* L) {
    lua_newtable(L);
    lua_pushcclosurek(L, l_renderobj_index, "__index", 0, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushcclosurek(L, l_renderobj_newindex, "__newindex", 0, nullptr);
    lua_setfield(L, -2, "__newindex");
    lua_pushcclosurek(L, l_renderobj_tostring, "__tostring", 0, nullptr);
    lua_setfield(L, -2, "__tostring");
    lua_setfield(L, LUA_REGISTRYINDEX, "DrawingMeta");
}

void register_drawing(lua_State* L, Runtime* rt) {
    drawing_rt_global() = rt;
    register_drawing_meta(L);

    // Drawing global table
    lua_newtable(L);
    lua_pushcclosurek(L, l_drawing_new, "new", 0, nullptr);
    lua_setfield(L, -2, "new");
    lua_setglobal(L, "Drawing");

    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"isrenderobj", l_isrenderobj},
        {"cleardrawcache", l_cleardrawcache},
        {"getrenderproperty", l_getrenderproperty},
        {"setrenderproperty", l_setrenderproperty},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

}
