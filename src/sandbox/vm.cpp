#include "internal.hpp"
#include <cstring>
#include <cstdio>

namespace rbxexec {

static std::unordered_map<lua_State*, Runtime*>& runtime_map() {
    static std::unordered_map<lua_State*, Runtime*> m;
    return m;
}

Runtime* runtime_of(lua_State* L) {
    if (!L) return nullptr;
    auto& m = runtime_map();
    lua_State* root = lua_mainthread(L);
    auto it = m.find(root);
    if (it != m.end()) return it->second;
    it = m.find(L);
    return it != m.end() ? it->second : nullptr;
}

void set_runtime(lua_State* L, Runtime* rt) {
    runtime_map()[L] = rt;
}

static int luaB_print_custom(lua_State* L) {
    Runtime* rt = runtime_of(L);
    int n = lua_gettop(L);
    std::string line;
    for (int i = 1; i <= n; i++) {
        if (i > 1) line += "\t";
        if (lua_type(L, i) == LUA_TSTRING) {
            size_t len = 0;
            const char* s = lua_tolstring(L, i, &len);
            if (s) line.append(s, len);
        } else if (lua_isnumber(L, i)) {
            char buf[64];
            snprintf(buf, sizeof(buf), "%.14g", lua_tonumber(L, i));
            line += buf;
        } else {
            line += lua_typename(L, lua_type(L, i));
        }
    }
    if (rt) rt->emit(line + "\n");
    return 0;
}

static void install_helpers(lua_State* L) {
    lua_pushcclosurek(L, luaB_print_custom, "print", 0, nullptr);
    lua_setglobal(L, "print");
    lua_pushcclosurek(L, luaB_print_custom, "warn", 0, nullptr);
    lua_setglobal(L, "warn");
}

static void register_all(lua_State* L, Runtime* rt) {
    install_helpers(L);
    register_env(L, rt);
    register_closures(L, rt);
    register_debug(L, rt);
    register_encoding(L, rt);
    register_filesystem(L, rt);
    register_http(L, rt);
    register_drawing(L, rt);
    register_metatable(L, rt);
    register_misc(L, rt);
    register_scripts(L, rt);
    register_instances(L, rt);
    register_signals(L, rt);
    register_reflection(L, rt);
    init_instances(L, rt);
}

static void init_state(Runtime* rt) {
    lua_State* L = luaL_newstate();
    rt->L = L;
    runtime_map()[L] = rt;
    luaL_openlibs(L);
    rt->globalsRef = lua_ref(L, LUA_GLOBALSINDEX);
    lua_rawgeti(L, LUA_REGISTRYINDEX, rt->globalsRef);
    rt->gameenvRef = lua_ref(L, -1);
    lua_pop(L, 1);
    register_all(L, rt);
    set_identity(L, 8);
}

Sandbox::Sandbox() {
    impl = new Impl();
    impl->rt = std::make_unique<Runtime>();
    init_state(impl->rt.get());
}

Sandbox::~Sandbox() {
    if (impl) {
        if (impl->rt) {
            if (impl->rt->L) {
                runtime_map().erase(impl->rt->L);
                lua_close(impl->rt->L);
                impl->rt->L = nullptr;
            }
        }
        delete impl;
        impl = nullptr;
    }
}

void Sandbox::setOutput(OutputFn fn) {
    if (impl && impl->rt) impl->rt->output = std::move(fn);
}

void* Sandbox::state() {
    return impl && impl->rt ? impl->rt->L : nullptr;
}

void Sandbox::reset() {
    if (!impl || !impl->rt) return;
    Runtime* rt = impl->rt.get();
    if (rt->L) {
        runtime_map().erase(rt->L);
        lua_close(rt->L);
        rt->L = nullptr;
    }
    rt->drawings.clear();
    rt->instances.clear();
    rt->connectionPool.clear();
    rt->signalConnections.clear();
    rt->threadNamecall.clear();
    rt->threadContexts.clear();
    rt->threadIds.clear();
    rt->globalsRef = LUA_NOREF;
    rt->gameenvRef = LUA_NOREF;
    rt->game = nullptr;
    rt->workspace = nullptr;
    rt->hui = nullptr;
    rt->nilInstance = nullptr;
    rt->nextInstanceId = 1;
    init_state(rt);
}

bool Sandbox::run(const std::string& source, const std::string& chunkName, std::string& errorOut) {
    if (!impl || !impl->rt || !impl->rt->L) { errorOut = "sandbox not initialized"; return false; }
    lua_State* L = impl->rt->L;
    Runtime* rt = impl->rt.get();

    lua_settop(L, 0);
    lua_rawgeti(L, LUA_REGISTRYINDEX, rt->globalsRef);
    int envIdx = lua_gettop(L); // env slot 1

    size_t bytecodeSize = 0;
    char* bytecode = luau_compile(source.c_str(), source.size(), nullptr, &bytecodeSize);
    if (!bytecode) {
        errorOut = "compile failed";
        lua_settop(L, 0);
        return false;
    }

    int loadRes = luau_load(L, chunkName.c_str(), bytecode, bytecodeSize, envIdx);
    free(bytecode);
    if (loadRes != 0) {
        size_t elen = 0;
        const char* emsg = lua_tolstring(L, -1, &elen);
        errorOut = emsg ? std::string(emsg, elen) : "load error";
        lua_settop(L, 0);
        return false;
    }

    int status = lua_pcall(L, 0, 0, 0);
    if (status != 0) {
        size_t elen = 0;
        const char* emsg = lua_tolstring(L, -1, &elen);
        errorOut = emsg ? std::string(emsg, elen) : "runtime error";
        lua_settop(L, 0);
        return false;
    }
    lua_settop(L, 0);
    return true;
}

}
