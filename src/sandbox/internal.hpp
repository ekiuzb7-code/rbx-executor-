#pragma once
#include "rbxexec/sandbox.hpp"
#include <lua.h>
#include <lualib.h>
#include <luacode.h>
#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <memory>
#include <mutex>

#include "lstate.h"
#include "lobject.h"
#include "lapi.h"
#include "lmem.h"
#include "ltable.h"
#include "lfunc.h"
#include "lgc.h"

namespace rbxexec {

struct DrawingRecord {
    int props_ref = LUA_NOREF;
    bool alive = true;
    std::string kind;
};

constexpr int kDrawingTag = 117;
constexpr int kInstanceTag = 118;

struct InstanceRecord {
    std::string className;
    std::string name;
    InstanceRecord* parent = nullptr;
    std::vector<InstanceRecord*> children;
    std::unordered_map<std::string, std::string> props;
    std::unordered_map<std::string, int> propRefs;
    std::unordered_map<std::string, int> callbacks;
    std::unordered_map<std::string, bool> scriptable;
    bool nilParent = false;
    bool destroyed = false;
    uint64_t id = 0;
    int objRef = LUA_NOREF;
};

struct SignalConnection {
    int cfunc_ref = LUA_NOREF;
    int lua_ref = LUA_NOREF;
    bool bOnce = false;
    bool enabled = true;
    std::string kind;
    bool disconnected = false;
};

struct Runtime {
    lua_State* L = nullptr;
    std::function<void(const std::string&)> output;
    std::vector<std::unique_ptr<DrawingRecord>> drawings;
    std::vector<std::unique_ptr<InstanceRecord>> instances;
    std::vector<SignalConnection> connectionPool;
    std::unordered_map<std::string, std::vector<int>> signalConnections;
    std::unordered_map<lua_State*, int> threadIds;
    std::unordered_map<lua_State*, int> threadContexts;
    std::unordered_map<lua_State*, std::string> threadNamecall;
    InstanceRecord* game = nullptr;
    InstanceRecord* workspace = nullptr;
    InstanceRecord* hui = nullptr;
    InstanceRecord* nilInstance = nullptr;
    uint64_t nextInstanceId = 1;
    int nextRef = 1;
    int gameenvRef = LUA_NOREF;
    int globalsRef = LUA_NOREF;

    void emit(const std::string& s) { if (output) output(s); }
};

struct Sandbox::Impl {
    std::unique_ptr<Runtime> rt;
};

Runtime* runtime_of(lua_State* L);
void set_runtime(lua_State* L, Runtime* rt);

// module registration
void register_env(lua_State* L, Runtime* rt);
void register_closures(lua_State* L, Runtime* rt);
void register_debug(lua_State* L, Runtime* rt);
void register_encoding(lua_State* L, Runtime* rt);
void register_filesystem(lua_State* L, Runtime* rt);
void register_http(lua_State* L, Runtime* rt);
void register_drawing(lua_State* L, Runtime* rt);
void register_metatable(lua_State* L, Runtime* rt);
void register_misc(lua_State* L, Runtime* rt);
void register_scripts(lua_State* L, Runtime* rt);
void register_instances(lua_State* L, Runtime* rt);
void register_signals(lua_State* L, Runtime* rt);
void register_reflection(lua_State* L, Runtime* rt);

// shared helpers
std::string sha384hex(const std::string& data);
std::string sha256hex(const std::string& data);
std::string base64_encode(const std::string& in);
std::string base64_decode(const std::string& in, bool& ok);
std::string lz4_compress_block(const std::string& in);
bool lz4_decompress_block(const std::string& in, std::string& out);
std::string ws_root();
std::string read_file_bytes(const std::string& path, bool& ok);
bool write_file_bytes(const std::string& path, const std::string& data);
bool path_exists(const std::string& path);
bool is_directory(const std::string& path);
std::string sanitize_rel(const std::string& p, bool& ok);
std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& s);
void mark_executor_proto(Proto* p);
bool is_executor_closure(Closure* c);
std::string closure_hash(Closure* c);
int get_identity(lua_State* L);
void set_identity(lua_State* L, int id);
int store_value(lua_State* L, int idx);

// instance subsystem
void init_instances(lua_State* L, Runtime* rt);
InstanceRecord* check_instance(lua_State* L, int idx);
InstanceRecord* to_instance(lua_State* L, int idx);
bool is_instance(lua_State* L, int idx);
InstanceRecord* new_instance(lua_State* L, Runtime* rt, const std::string& className,
                              InstanceRecord* parent, const std::string& name);
void push_instance(lua_State* L, InstanceRecord* rec, bool cloned = false);
void set_instance_prop(lua_State* L, InstanceRecord* rec, const std::string& key, int valueIdx);
void set_instance_prop_string(InstanceRecord* rec, const std::string& key, const std::string& value);
std::string instance_class_name(InstanceRecord* rec);
std::string instance_name(InstanceRecord* rec);
InstanceRecord* instance_parent(InstanceRecord* rec);
bool instance_is_a(InstanceRecord* rec, const std::string& className);
std::vector<InstanceRecord*> instance_descendants(InstanceRecord* root);
InstanceRecord* find_nil_instance(Runtime* rt, InstanceRecord* parent, const std::string& className);
void set_namecall_atom(lua_State* L, const std::string& method);
std::string get_current_namecall(lua_State* L);
bool get_instance_property(lua_State* L, InstanceRecord* rec, const std::string& key);
void push_signal_object(lua_State* L, Runtime* rt, InstanceRecord* rec, const std::string& signalName);
std::string get_signal_key(lua_State* L, int idx);
void invoke_signal(lua_State* L, Runtime* rt, const std::string& key, int argStart, int argCount);
void register_signal_meta(lua_State* L);

inline Closure* closure_at(lua_State* L, int idx) {
    return clvalue(const_cast<TValue*>(luaA_toobject(L, idx)));
}

inline LuaTable* table_at(lua_State* L, int idx) {
    return hvalue(const_cast<TValue*>(luaA_toobject(L, idx)));
}

inline void push_gcobject(lua_State* L, GCObject* gc, int tt) {
    TValue tv;
    tv.value.gc = gc;
    tv.tt = tt;
    tv.extra[0] = 0;
    luaA_pushvalue(L, &tv);
}

inline void push_closure_value(lua_State* L, Closure* c) {
    push_gcobject(L, obj2gco(c), LUA_TFUNCTION);
}

}
