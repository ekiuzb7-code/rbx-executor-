#include "internal.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace rbxexec {

static InstanceRecord* make_record(Runtime* rt, const std::string& className,
                                   const std::string& name, InstanceRecord* parent) {
    auto ptr = std::make_unique<InstanceRecord>();
    InstanceRecord* rec = ptr.get();
    rec->id = rt->nextInstanceId++;
    rec->className = className;
    rec->name = name;
    rec->parent = parent;
    rec->nilParent = (!parent || parent == rt->nilInstance);
    rec->objRef = LUA_NOREF;
    if (parent) parent->children.push_back(rec);
    rt->instances.push_back(std::move(ptr));
    return rec;
}

InstanceRecord* to_instance(lua_State* L, int idx) {
    if (!L || lua_type(L, idx) != LUA_TUSERDATA) return nullptr;
    if (lua_userdatatag(L, idx) != kInstanceTag) return nullptr;
    if (lua_rawlen(L, idx) < sizeof(InstanceRecord*)) return nullptr;
    InstanceRecord* rec = nullptr;
    memcpy(&rec, lua_touserdata(L, idx), sizeof(rec));
    return rec;
}

bool is_instance(lua_State* L, int idx) { return to_instance(L, idx) != nullptr; }

InstanceRecord* check_instance(lua_State* L, int idx) {
    InstanceRecord* rec = to_instance(L, idx);
    if (!rec) luaL_typeerror(L, idx, "Instance");
    return rec;
}

void push_instance(lua_State* L, InstanceRecord* rec, bool cloned) {
    (void)cloned;
    if (!rec) { lua_pushnil(L); return; }
    void* mem = lua_newuserdatatagged(L, sizeof(InstanceRecord*), kInstanceTag);
    memcpy(mem, &rec, sizeof(rec));
    lua_pushstring(L, "InstanceMeta");
    lua_rawget(L, LUA_REGISTRYINDEX);
    if (lua_istable(L, -1)) lua_setmetatable(L, -2);
    else lua_pop(L, 1);
}

InstanceRecord* new_instance(lua_State* L, Runtime* rt, const std::string& className,
                              InstanceRecord* parent, const std::string& name) {
    (void)L;
    if (!rt) return nullptr;
    if (!parent) parent = rt->nilInstance;
    return make_record(rt, className, name, parent);
}

std::string instance_class_name(InstanceRecord* rec) { return rec ? rec->className : ""; }
std::string instance_name(InstanceRecord* rec) { return rec ? rec->name : ""; }
InstanceRecord* instance_parent(InstanceRecord* rec) { return rec ? rec->parent : nullptr; }

bool instance_is_a(InstanceRecord* rec, const std::string& className) {
    if (!rec) return false;
    if (rec->className == className) return true;
    static const std::unordered_map<std::string, std::vector<std::string>> hierarchy = {
        {"Part", {"BasePart", "PVInstance", "Instance"}},
        {"MeshPart", {"BasePart", "PVInstance", "Instance"}},
        {"WedgePart", {"BasePart", "PVInstance", "Instance"}},
        {"SpawnLocation", {"Part", "BasePart", "PVInstance", "Instance"}},
        {"Folder", {"Instance"}},
        {"Model", {"PVInstance", "Instance"}},
        {"Script", {"LuaSourceContainer", "BaseScript", "Instance"}},
        {"LocalScript", {"LuaSourceContainer", "BaseScript", "Instance"}},
        {"ModuleScript", {"LuaSourceContainer", "Instance"}},
        {"Player", {"Instance"}},
        {"Players", {"Instance"}},
        {"Workspace", {"Model", "PVInstance", "Instance"}},
        {"DataModel", {"Instance"}},
        {"ReplicatedStorage", {"Instance"}},
        {"Humanoid", {"Instance"}},
        {"ClickDetector", {"Instance"}},
        {"ProximityPrompt", {"Instance"}},
        {"RemoteEvent", {"BaseRemoteEvent", "Instance"}},
        {"RemoteFunction", {"Instance"}},
        {"BindableEvent", {"Instance"}},
        {"GuiObject", {"GuiBase2d", "Instance"}},
        {"Frame", {"GuiObject", "GuiBase2d", "Instance"}},
        {"TextLabel", {"GuiObject", "GuiBase2d", "Instance"}},
    };
    auto it = hierarchy.find(rec->className);
    if (it == hierarchy.end()) return className == "Instance";
    return std::find(it->second.begin(), it->second.end(), className) != it->second.end();
}

std::vector<InstanceRecord*> instance_descendants(InstanceRecord* root) {
    std::vector<InstanceRecord*> out;
    if (!root) return out;
    std::vector<InstanceRecord*> stack(root->children.begin(), root->children.end());
    while (!stack.empty()) {
        InstanceRecord* cur = stack.back();
        stack.pop_back();
        if (!cur) continue;
        out.push_back(cur);
        stack.insert(stack.end(), cur->children.begin(), cur->children.end());
    }
    return out;
}

InstanceRecord* find_nil_instance(Runtime* rt, InstanceRecord* parent, const std::string& className) {
    if (!rt) return nullptr;
    for (auto& up : rt->instances) {
        InstanceRecord* r = up.get();
        if (!r || r->destroyed) continue;
        if (!className.empty() && r->className != className) continue;
        if (r->parent == parent || (r->nilParent && parent == rt->nilInstance)) return r;
    }
    return nullptr;
}

void set_namecall_atom(lua_State* L, const std::string& method) {
    Runtime* rt = runtime_of(L);
    if (rt) rt->threadNamecall[L] = method;
}

std::string get_current_namecall(lua_State* L) {
    if (!L) return "";
    const char* atom = lua_namecallatom(L, nullptr);
    Runtime* rt = runtime_of(L);
    if (atom && *atom) {
        if (rt) rt->threadNamecall[L] = atom;
        return atom;
    }
    if (rt) {
        auto it = rt->threadNamecall.find(L);
        if (it != rt->threadNamecall.end()) return it->second;
    }
    return "";
}

std::string get_signal_key(lua_State* L, int idx) {
    if (!L || !lua_istable(L, idx)) return "";
    lua_pushstring(L, "SignalKey");
    lua_rawget(L, idx);
    std::string key;
    if (lua_isstring(L, -1)) key = lua_tostring(L, -1);
    lua_pop(L, 1);
    return key;
}

static const char* kSignalMetaName = "SignalMeta";
static const char* kConnMetaName = "SignalConnectionMeta";

static int l_conn_disconnect(lua_State* L);
static int l_conn_enable(lua_State* L);
static int l_conn_disable(lua_State* L);
static int l_sig_connect(lua_State* L);
static int l_sig_once(lua_State* L);
static int l_sig_wait(lua_State* L);
static int l_sig_namecall(lua_State* L);

static void push_connection_object(lua_State* L, Runtime* rt, const std::string& key, int luaRef) {
    (void)rt;
    lua_newtable(L);
    lua_pushstring(L, key.c_str());
    lua_setfield(L, -2, "SignalKey");
    lua_pushinteger(L, luaRef);
    lua_setfield(L, -2, "ConnRef");
    lua_pushboolean(L, 1);
    lua_setfield(L, -2, "Enabled");
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "Once");
    lua_pushcclosurek(L, l_conn_disconnect, "Disconnect", 0, nullptr);
    lua_setfield(L, -2, "Disconnect");
    lua_pushcclosurek(L, l_conn_enable, "Enable", 0, nullptr);
    lua_setfield(L, -2, "Enable");
    lua_pushcclosurek(L, l_conn_disable, "Disable", 0, nullptr);
    lua_setfield(L, -2, "Disable");
}

static SignalConnection* find_connection(Runtime* rt, int ref) {
    if (!rt) return nullptr;
    for (auto& c : rt->connectionPool) if (c.lua_ref == ref) return &c;
    return nullptr;
}

static bool connection_is_enabled(Runtime* rt, int ref) {
    SignalConnection* c = find_connection(rt, ref);
    return c ? (c->enabled && !c->disconnected) : true;
}

void invoke_signal(lua_State* L, Runtime* rt, const std::string& key, int argStart, int argCount) {
    if (!rt || !L) return;
    auto it = rt->signalConnections.find(key);
    if (it == rt->signalConnections.end()) return;
    std::vector<int> refs = it->second;
    std::vector<int> fired;
    for (int ref : refs) {
        SignalConnection* c = find_connection(rt, ref);
        if (c && (c->disconnected || !c->enabled)) continue;
        lua_rawgeti(L, LUA_REGISTRYINDEX, ref);
        if (!lua_isfunction(L, -1)) { lua_pop(L, 1); continue; }
        for (int i = 0; i < argCount; ++i) lua_pushvalue(L, argStart + i);
        if (lua_pcall(L, argCount, 0, 0) != 0) {
            rt->emit(std::string("signal error: ") + lua_tostring(L, -1) + "\n");
            lua_pop(L, 1);
        }
        c = find_connection(rt, ref);
        if (c && c->bOnce) { c->disconnected = true; c->enabled = false; fired.push_back(ref); }
    }
    if (!fired.empty()) {
        auto& vec = it->second;
        for (int ref : fired) vec.erase(std::remove(vec.begin(), vec.end(), ref), vec.end());
    }
}

static int l_conn_disconnect(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (!lua_istable(L, 1)) return 0;
    lua_getfield(L, 1, "ConnRef");
    int ref = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    if (SignalConnection* c = find_connection(rt, ref)) { c->disconnected = true; c->enabled = false; }
    lua_pushstring(L, "SignalKey");
    lua_rawget(L, 1);
    std::string key = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    if (rt && !key.empty()) {
        auto it = rt->signalConnections.find(key);
        if (it != rt->signalConnections.end()) {
            auto& v = it->second;
            v.erase(std::remove(v.begin(), v.end(), ref), v.end());
        }
    }
    lua_pushboolean(L, 0);
    lua_setfield(L, 1, "Enabled");
    return 0;
}

static int l_conn_enable(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (!lua_istable(L, 1)) return 0;
    lua_getfield(L, 1, "ConnRef");
    int ref = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    if (SignalConnection* c = find_connection(rt, ref)) { c->enabled = true; c->disconnected = false; }
    lua_pushboolean(L, 1);
    lua_setfield(L, 1, "Enabled");
    return 0;
}

static int l_conn_disable(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (!lua_istable(L, 1)) return 0;
    lua_getfield(L, 1, "ConnRef");
    int ref = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    if (SignalConnection* c = find_connection(rt, ref)) { c->enabled = false; }
    lua_pushboolean(L, 0);
    lua_setfield(L, 1, "Enabled");
    return 0;
}

static int connect_common(lua_State* L, bool once) {
    Runtime* rt = runtime_of(L);
    std::string key = get_signal_key(L, 1);
    if (key.empty()) {
        const char* k2 = lua_isstring(L, 1) ? lua_tostring(L, 1) : "";
        key = k2 ? k2 : "";
    }
    if (key.empty() || !lua_isfunction(L, 2)) luaL_error(L, "invalid signal or callback");
    lua_pushvalue(L, 2);
    int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    SignalConnection sc;
    sc.lua_ref = ref;
    sc.bOnce = once;
    sc.enabled = true;
    sc.disconnected = false;
    sc.kind = key;
    if (rt) {
        rt->connectionPool.push_back(sc);
        rt->signalConnections[key].push_back(ref);
    }
    push_connection_object(L, rt, key, ref);
    if (once) {
        lua_pushboolean(L, 1);
        lua_setfield(L, -2, "Once");
        SignalConnection* c = find_connection(rt, ref);
        if (c) c->bOnce = true;
    }
    return 1;
}

static int l_sig_connect(lua_State* L) { return connect_common(L, false); }
static int l_sig_once(lua_State* L) { return connect_common(L, true); }

static int l_sig_wait(lua_State* L) {
    (void)L;
    return 0;
}

static int l_sig_namecall(lua_State* L) {
    std::string m = get_current_namecall(L);
    if (m == "Connect" || m == "connect") return l_sig_connect(L);
    if (m == "Once" || m == "once") return l_sig_once(L);
    if (m == "Wait" || m == "wait") return l_sig_wait(L);
    lua_pushnil(L);
    return 1;
}

void register_signal_meta(lua_State* L) {
    lua_newtable(L);
    lua_pushcclosurek(L, l_sig_connect, "Connect", 0, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushcclosurek(L, l_sig_namecall, "__namecall", 0, nullptr);
    lua_setfield(L, -2, "__namecall");
    lua_pushstring(L, "Signal");
    lua_setfield(L, -2, "__type");
    lua_pushcclosurek(L, l_sig_namecall, "__index", 0, nullptr);
    lua_setfield(L, -2, "__index");
    lua_setfield(L, LUA_REGISTRYINDEX, kSignalMetaName);
    (void)kConnMetaName;
}

void push_signal_object(lua_State* L, Runtime* rt, InstanceRecord* rec, const std::string& signalName) {
    lua_newtable(L);
    std::string key = std::to_string(rec ? rec->id : 0) + ":" + signalName;
    lua_pushstring(L, key.c_str());
    lua_setfield(L, -2, "SignalKey");
    lua_pushstring(L, signalName.c_str());
    lua_setfield(L, -2, "Name");
    lua_pushstring(L, "RBXScriptSignal");
    lua_setfield(L, -2, "__type");
    (void)rt;
    lua_pushstring(L, kSignalMetaName);
    lua_rawget(L, LUA_REGISTRYINDEX);
    if (lua_istable(L, -1)) lua_setmetatable(L, -2);
    else lua_pop(L, 1);
    lua_pushcclosurek(L, l_sig_connect, "Connect", 0, nullptr);
    lua_setfield(L, -2, "Connect");
    lua_pushcclosurek(L, l_sig_once, "Once", 0, nullptr);
    lua_setfield(L, -2, "Once");
    lua_pushcclosurek(L, l_sig_wait, "Wait", 0, nullptr);
    lua_setfield(L, -2, "Wait");
}

bool get_instance_property(lua_State* L, InstanceRecord* rec, const std::string& key) {
    if (!rec) return false;
    if (key == "Name") { lua_pushstring(L, rec->name.c_str()); return true; }
    if (key == "ClassName") { lua_pushstring(L, rec->className.c_str()); return true; }
    if (key == "Parent") {
        if (rec->parent) push_instance(L, rec->parent);
        else lua_pushnil(L);
        return true;
    }
    auto bit = rec->propRefs.find(key);
    if (bit != rec->propRefs.end()) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, bit->second);
        return true;
    }
    auto pit = rec->props.find(key);
    if (pit != rec->props.end()) { lua_pushstring(L, pit->second.c_str()); return true; }
    // common defaults
    if (key == "Value") { lua_pushinteger(L, 0); return true; }
    if (key == "Enabled") { lua_pushboolean(L, 1); return true; }
    if (key == "Visible") { lua_pushboolean(L, 1); return true; }
    if (key == "HoldDuration") { lua_pushnumber(L, 0.0); return true; }
    if (key == "MaxActivationDistance") { lua_pushnumber(L, 10.0); return true; }
    if (key == "ChipType") { lua_pushnil(L); return true; }
    return false;
}

void set_instance_prop_string(InstanceRecord* rec, const std::string& key, const std::string& value) {
    if (!rec) return;
    if (key == "Name") { rec->name = value; return; }
    if (key == "ClassName") { rec->className = value; return; }
    rec->props[key] = value;
}

void set_instance_prop(lua_State* L, InstanceRecord* rec, const std::string& key, int valueIdx) {
    if (!rec) return;
    if (key == "Name") {
        if (lua_isstring(L, valueIdx)) rec->name = lua_tostring(L, valueIdx);
        return;
    }
    if (key == "Parent") {
        if (lua_isnil(L, valueIdx)) { rec->parent = nullptr; rec->nilParent = true; return; }
        InstanceRecord* p = to_instance(L, valueIdx);
        if (p) {
            if (rec->parent) {
                auto& kids = rec->parent->children;
                kids.erase(std::remove(kids.begin(), kids.end(), rec), kids.end());
            }
            rec->parent = p;
            rec->nilParent = false;
            p->children.push_back(rec);
        }
        return;
    }
    auto old = rec->propRefs.find(key);
    if (old != rec->propRefs.end() && old->second != LUA_NOREF) {
        lua_unref(L, old->second);
        rec->propRefs.erase(old);
    }
    lua_pushvalue(L, valueIdx);
    int ref = store_value(L, -1);
    lua_pop(L, 1);
    rec->propRefs[key] = ref;
    if (lua_isstring(L, valueIdx)) rec->props[key] = lua_tostring(L, valueIdx);
}

static int l_inst_index(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    std::string key = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    if (key == "Name" || key == "ClassName" || key == "Parent" ||
        rec->propRefs.count(key) || rec->props.count(key)) {
        get_instance_property(L, rec, key);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

static int l_inst_newindex(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    std::string key = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    set_instance_prop(L, rec, key, 3);
    return 0;
}

static int l_inst_tostring(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    lua_pushfstring(L, "%s(%s)", rec->name.c_str(), rec->className.c_str());
    return 1;
}

static int l_inst_eq(lua_State* L) {
    InstanceRecord* a = to_instance(L, 1);
    InstanceRecord* b = to_instance(L, 2);
    lua_pushboolean(L, (a && b && a == b) ? 1 : 0);
    return 1;
}

static int l_inst_method(lua_State* L, const std::string& m);

static int l_inst_namecall(lua_State* L) {
    std::string m = get_current_namecall(L);
    if (m.empty() && lua_isstring(L, 1)) m = lua_tostring(L, 1);
    return l_inst_method(L, m);
}

static int l_inst_method(lua_State* L, const std::string& m) {
    InstanceRecord* rec = lua_type(L, 1) == LUA_TUSERDATA ? check_instance(L, 1) : nullptr;
    if (!rec && lua_type(L, 1) == LUA_TSTRING) return l_inst_namecall(L);
    if (!rec) luaL_typeerror(L, 1, "Instance");
    Runtime* rt = runtime_of(L);
    if (m == "IsA") {
        const char* cls = luaL_checkstring(L, 2);
        lua_pushboolean(L, instance_is_a(rec, cls) ? 1 : 0);
        return 1;
    }
    if (m == "GetChildren") {
        lua_newtable(L);
        int n = 0;
        for (InstanceRecord* c : rec->children) {
            if (!c || c->destroyed) continue;
            push_instance(L, c);
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }
    if (m == "GetDescendants") {
        lua_newtable(L);
        int n = 0;
        for (InstanceRecord* c : instance_descendants(rec)) {
            if (!c || c->destroyed) continue;
            push_instance(L, c);
            lua_rawseti(L, -2, ++n);
        }
        return 1;
    }
    if (m == "FindFirstChild") {
        const char* nm = luaL_checkstring(L, 2);
        bool recursive = lua_toboolean(L, 3) != 0;
        InstanceRecord* found = nullptr;
        if (recursive) {
            for (InstanceRecord* c : instance_descendants(rec))
                if (c && !c->destroyed && c->name == nm) { found = c; break; }
        } else {
            for (InstanceRecord* c : rec->children)
                if (c && !c->destroyed && c->name == nm) { found = c; break; }
        }
        if (found) push_instance(L, found); else lua_pushnil(L);
        return 1;
    }
    if (m == "FindFirstChildOfClass") {
        const char* cls = luaL_checkstring(L, 2);
        InstanceRecord* found = nullptr;
        for (InstanceRecord* c : rec->children)
            if (c && !c->destroyed && c->className == cls) { found = c; break; }
        if (found) push_instance(L, found); else lua_pushnil(L);
        return 1;
    }
    if (m == "FindFirstChildWhichIsA") {
        const char* cls = luaL_checkstring(L, 2);
        InstanceRecord* found = nullptr;
        for (InstanceRecord* c : rec->children)
            if (c && !c->destroyed && instance_is_a(c, cls)) { found = c; break; }
        if (found) push_instance(L, found); else lua_pushnil(L);
        return 1;
    }
    if (m == "WaitForChild") {
        const char* nm = luaL_checkstring(L, 2);
        InstanceRecord* found = nullptr;
        for (InstanceRecord* c : instance_descendants(rec))
            if (c && !c->destroyed && c->name == nm) { found = c; break; }
        if (found) push_instance(L, found); else lua_pushnil(L);
        return 1;
    }
    if (m == "GetPropertyChangedSignal") {
        const char* prop = luaL_checkstring(L, 2);
        push_signal_object(L, rt, rec, std::string("Changed:") + prop);
        return 1;
    }
    if (m == "Destroy") {
        rec->destroyed = true;
        if (rec->parent) {
            auto& kids = rec->parent->children;
            kids.erase(std::remove(kids.begin(), kids.end(), rec), kids.end());
        }
        rec->parent = rt ? rt->nilInstance : nullptr;
        rec->nilParent = true;
        for (auto& up : rt->instances) {
            if (up.get() == rec) { up.reset(); break; }
        }
        lua_pushnil(L);
        return 1;
    }
    if (m == "Clone") {
        static const int kMaxCloneDepth = 8;
        InstanceRecord* copy = make_record(rt, rec->className, rec->name, rt->nilInstance);
        copy->props = rec->props;
        std::function<void(InstanceRecord*, InstanceRecord*, int)> cloneKids =
            [&](InstanceRecord* src, InstanceRecord* dst, int depth) {
                if (depth >= kMaxCloneDepth) return;
                for (InstanceRecord* c : src->children) {
                    if (!c || c->destroyed) continue;
                    InstanceRecord* cc = make_record(rt, c->className, c->name, dst);
                    cc->props = c->props;
                    cloneKids(c, cc, depth + 1);
                }
            };
        cloneKids(rec, copy, 0);
        push_instance(L, copy, true);
        return 1;
    }
    if (m == "GetFullName") {
        std::vector<std::string> parts;
        for (InstanceRecord* cur = rec; cur && cur != rt->nilInstance; cur = cur->parent)
            if (!cur->name.empty()) parts.push_back(cur->name);
        std::reverse(parts.begin(), parts.end());
        std::string full;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i) full += ".";
            full += parts[i];
        }
        lua_pushstring(L, full.c_str());
        return 1;
    }
    if (m == "IsDescendantOf") {
        InstanceRecord* target = check_instance(L, 2);
        bool ok = false;
        for (InstanceRecord* cur = rec->parent; cur; cur = cur->parent)
            if (cur == target) { ok = true; break; }
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    if (m == "IsAncestorOf") {
        InstanceRecord* target = check_instance(L, 2);
        bool ok = false;
        for (InstanceRecord* cur = target->parent; cur; cur = cur->parent)
            if (cur == rec) { ok = true; break; }
        lua_pushboolean(L, ok ? 1 : 0);
        return 1;
    }
    if (m == "GetAttribute") {
        const char* attr = luaL_checkstring(L, 2);
        std::string key = std::string("__attr:") + attr;
        if (!get_instance_property(L, rec, key)) lua_pushnil(L);
        return 1;
    }
    if (m == "SetAttribute") {
        const char* attr = luaL_checkstring(L, 2);
        std::string key = std::string("__attr:") + attr;
        set_instance_prop(L, rec, key, 3);
        return 0;
    }
    if (m == "GetAttributes") {
        lua_newtable(L);
        for (auto& kv : rec->propRefs) {
            if (kv.first.rfind("__attr:", 0) != 0) continue;
            lua_pushstring(L, kv.first.c_str() + 7);
            lua_rawgeti(L, LUA_REGISTRYINDEX, kv.second);
            lua_settable(L, -3);
        }
        return 1;
    }
    if (m == "GetPivot") {
        lua_newtable(L);
        lua_pushnumber(L, 0); lua_setfield(L, -2, "X");
        lua_pushnumber(L, 0); lua_setfield(L, -2, "Y");
        lua_pushnumber(L, 0); lua_setfield(L, -2, "Z");
        return 1;
    }
    if (m == "Connect" || m == "Once") {
        // fallback for signals used as method
        lua_pushnil(L);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

static int l_inst_index_wrapper(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    if (lua_type(L, 2) == LUA_TSTRING) {
        std::string key = lua_tostring(L, 2);
        if (key == "Name" || key == "ClassName" || key == "Parent" ||
            rec->propRefs.count(key) || rec->props.count(key)) {
            get_instance_property(L, rec, key);
            return 1;
        }
        // signal properties
        static const std::unordered_set<std::string> signals = {
            "Changed", "ChildAdded", "ChildRemoved", "DescendantAdded",
            "DescendantRemoving", "Destroying", "Touched", "TouchEnded",
            "Activated", "MouseClick", "MouseButton1Click", "MouseButton2Click",
            "Triggered", "PromptButtonHoldBegan", "PromptButtonHoldEnded",
            "PromptTriggered", "Triggered", "OnServerEvent", "OnClientEvent",
            "CharacterAdded", "CharacterRemoving", "PlayerAdded", "PlayerRemoving"
        };
        if (signals.count(key)) {
            push_signal_object(L, runtime_of(L), rec, key);
            return 1;
        }
        // return method function wrapper
        lua_pushstring(L, key.c_str());
        lua_pushcclosurek(L, l_inst_namecall, key.c_str(), 1, nullptr);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

void init_instances(lua_State* L, Runtime* rt) {
    lua_newtable(L);
    lua_pushcclosurek(L, l_inst_index_wrapper, "__index", 0, nullptr);
    lua_setfield(L, -2, "__index");
    lua_pushcclosurek(L, l_inst_newindex, "__newindex", 0, nullptr);
    lua_setfield(L, -2, "__newindex");
    lua_pushcclosurek(L, l_inst_namecall, "__namecall", 0, nullptr);
    lua_setfield(L, -2, "__namecall");
    lua_pushcclosurek(L, l_inst_tostring, "__tostring", 0, nullptr);
    lua_setfield(L, -2, "__tostring");
    lua_pushcclosurek(L, l_inst_eq, "__eq", 0, nullptr);
    lua_setfield(L, -2, "__eq");
    lua_pushstring(L, "Instance");
    lua_setfield(L, -2, "__type");
    lua_setfield(L, LUA_REGISTRYINDEX, "InstanceMeta");
    register_signal_meta(L);

    rt->nilInstance = make_record(rt, "nil", "nil", nullptr);
    rt->nilInstance->nilParent = true;
    rt->game = make_record(rt, "DataModel", "Game", rt->nilInstance);
    rt->workspace = make_record(rt, "Workspace", "Workspace", rt->game);
    rt->hui = make_record(rt, "Folder", "hui", rt->game);
    make_record(rt, "Players", "Players", rt->game);
    make_record(rt, "ReplicatedStorage", "ReplicatedStorage", rt->game);

    push_instance(L, rt->game);
    lua_setglobal(L, "game");
    push_instance(L, rt->workspace);
    lua_setglobal(L, "workspace");
    push_instance(L, rt->hui);
    lua_setglobal(L, "hui");
}

static int l_cloneref(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    push_instance(L, rec, true);
    return 1;
}

static int l_compareinstances(lua_State* L) {
    InstanceRecord* a = check_instance(L, 1);
    InstanceRecord* b = check_instance(L, 2);
    lua_pushboolean(L, (a == b && !a->destroyed) ? 1 : 0);
    return 1;
}

static int l_getinstances(lua_State* L) {
    Runtime* rt = runtime_of(L);
    lua_newtable(L);
    int n = 0;
    if (rt) {
        for (auto& up : rt->instances) {
            InstanceRecord* r = up.get();
            if (!r || r->destroyed) continue;
            push_instance(L, r);
            lua_rawseti(L, -2, ++n);
        }
    }
    return 1;
}

static int l_getnilinstances(lua_State* L) {
    Runtime* rt = runtime_of(L);
    lua_newtable(L);
    int n = 0;
    if (rt) {
        for (auto& up : rt->instances) {
            InstanceRecord* r = up.get();
            if (!r || r->destroyed) continue;
            if (r->parent && r->parent != rt->nilInstance) continue;
            push_instance(L, r);
            lua_rawseti(L, -2, ++n);
        }
    }
    return 1;
}

static int l_gethui(lua_State* L) {
    Runtime* rt = runtime_of(L);
    if (rt && rt->hui) push_instance(L, rt->hui);
    else lua_pushnil(L);
    return 1;
}

static int l_fireclickdetector(lua_State* L) {
    InstanceRecord* detector = check_instance(L, 1);
    (void)luaL_optnumber(L, 2, 0.0);
    const char* event = luaL_optstring(L, 3, "MouseClick");
    Runtime* rt = runtime_of(L);
    std::string key = std::to_string(detector->id) + ":" + event;
    invoke_signal(L, rt, key, 2, 0);
    // fire clicked events on ancestors too
    std::string alt = std::to_string(detector->id) + ":Clicked";
    invoke_signal(L, rt, alt, 2, 0);
    return 0;
}

static int l_fireproximityprompt(lua_State* L) {
    InstanceRecord* prompt = check_instance(L, 1);
    Runtime* rt = runtime_of(L);
    invoke_signal(L, rt, std::to_string(prompt->id) + ":Triggered", 1, 0);
    return 0;
}

static int l_firetouchinterest(lua_State* L) {
    InstanceRecord* p1 = check_instance(L, 1);
    InstanceRecord* p2 = check_instance(L, 2);
    int state = lua_tointeger(L, 3);
    Runtime* rt = runtime_of(L);
    (void)p2;
    // toggle semantics: true/0 touch start, false/1 end; call touch signals
    if (lua_isboolean(L, 3) ? lua_toboolean(L, 3) != 0 : state == 0) {
        invoke_signal(L, rt, std::to_string(p1->id) + ":Touched", 1, 0);
    } else {
        invoke_signal(L, rt, std::to_string(p1->id) + ":TouchEnded", 1, 0);
    }
    return 0;
}

static int l_getcallbackvalue(lua_State* L) {
    InstanceRecord* rec = check_instance(L, 1);
    std::string prop = lua_isstring(L, 2) ? lua_tostring(L, 2) : "";
    auto it = rec->callbacks.find(prop);
    if (it != rec->callbacks.end()) lua_rawgeti(L, LUA_REGISTRYINDEX, it->second);
    else lua_pushnil(L);
    return 1;
}

void register_instances(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"cloneref", l_cloneref},
        {"compareinstances", l_compareinstances},
        {"getinstances", l_getinstances},
        {"getnilinstances", l_getnilinstances},
        {"gethui", l_gethui},
        {"fireclickdetector", l_fireclickdetector},
        {"fireproximityprompt", l_fireproximityprompt},
        {"firetouchinterest", l_firetouchinterest},
        {"getcallbackvalue", l_getcallbackvalue},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

} // namespace rbxexec
