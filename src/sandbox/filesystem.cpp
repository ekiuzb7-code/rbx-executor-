#include "internal.hpp"
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <windows.h>
#include <shlobj.h>

namespace fs = std::filesystem;

namespace rbxexec {

std::string ws_root() {
    static std::string root;
    if (!root.empty()) return root;
    wchar_t path[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path))) {
        root = wide_to_utf8(path) + "\\rbxexec\\workspace";
    } else {
        root = "C:\\rbxexec_workspace";
    }
    std::error_code ec;
    fs::create_directories(root, ec);
    return root;
}

static std::string resolve_path(const std::string& rel, bool& ok) {
    ok = true;
    std::string clean = rel;
    std::replace(clean.begin(), clean.end(), '\\', '/');
    while (!clean.empty() && clean[0] == '/') clean.erase(clean.begin());
    if (clean.find("..") != std::string::npos || clean.find(':') != std::string::npos) {
        ok = false;
        return "";
    }
    return ws_root() + "\\" + clean;
}

bool path_exists(const std::string& p) {
    std::error_code ec;
    return fs::exists(fs::u8path(p), ec);
}

bool is_directory(const std::string& p) {
    std::error_code ec;
    return fs::is_directory(fs::u8path(p), ec);
}

std::string read_file_bytes(const std::string& path, bool& ok) {
    ok = false;
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return "";
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    ok = true;
    return data;
}

bool write_file_bytes(const std::string& path, const std::string& data) {
    std::error_code ec;
    fs::create_directories(fs::path(fs::u8path(path)).parent_path(), ec);
    std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), (std::streamsize)data.size());
    return f.good();
}

static int l_readfile(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    bool rok = false;
    std::string data = read_file_bytes(full, rok);
    if (!rok) { luaL_error(L, "could not read file '%s'", p); return 0; }
    lua_pushlstring(L, data.data(), data.size());
    return 1;
}

static int l_writefile(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    size_t len = 0;
    const char* data = luaL_checklstring(L, 2, &len);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    if (!write_file_bytes(full, std::string(data, len))) { luaL_error(L, "could not write file"); return 0; }
    return 0;
}

static int l_appendfile(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    size_t len = 0;
    const char* data = luaL_checklstring(L, 2, &len);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    std::ofstream f(fs::u8path(full), std::ios::binary | std::ios::app);
    if (!f) { luaL_error(L, "could not append file"); return 0; }
    f.write(data, (std::streamsize)len);
    return 0;
}

static int l_delfile(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    std::error_code ec;
    fs::remove(fs::u8path(full), ec);
    return 0;
}

static int l_isfile(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { lua_pushboolean(L, 0); return 1; }
    std::error_code ec;
    lua_pushboolean(L, fs::is_regular_file(fs::u8path(full), ec) ? 1 : 0);
    return 1;
}

static int l_isfolder(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { lua_pushboolean(L, 0); return 1; }
    std::error_code ec;
    lua_pushboolean(L, fs::is_directory(fs::u8path(full), ec) ? 1 : 0);
    return 1;
}

static int l_makefolder(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    std::error_code ec;
    fs::create_directories(fs::u8path(full), ec);
    return 0;
}

static int l_delfolder(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    std::error_code ec;
    fs::remove_all(fs::u8path(full), ec);
    return 0;
}

static int l_listfiles(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    lua_newtable(L);
    std::error_code ec;
    int idx = 1;
    std::string prefix = full;
    if (!prefix.empty() && prefix.back() != '\\') prefix += '\\';
    if (fs::exists(fs::u8path(full), ec)) {
        for (auto it = fs::directory_iterator(fs::u8path(full), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
            std::string name = wide_to_utf8(it->path().filename().wstring());
            std::string entry = std::string(p) + "/" + name;
            lua_pushlstring(L, entry.data(), entry.size());
            lua_rawseti(L, -2, idx++);
        }
    }
    return 1;
}

static int l_getcustomasset(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    if (!path_exists(full)) { luaL_error(L, "file does not exist"); return 0; }
    std::string out = "rbxasset://" + std::string(p);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

static int l_loadfile(lua_State* L) {
    Runtime* rt = runtime_of(L);
    const char* p = luaL_checkstring(L, 1);
    bool ok = false;
    std::string full = resolve_path(p, ok);
    if (!ok) { luaL_error(L, "invalid path"); return 0; }
    bool rok = false;
    std::string src = read_file_bytes(full, rok);
    if (!rok) { luaL_error(L, "could not read file"); return 0; }
    lua_rawgeti(L, LUA_REGISTRYINDEX, rt->globalsRef);
    int envIdx = lua_gettop(L);
    size_t sz = 0;
    char* bc = luau_compile(src.c_str(), src.size(), nullptr, &sz);
    if (!bc) { luaL_error(L, "compile failed"); return 0; }
    int res = luau_load(L, p, bc, sz, envIdx);
    free(bc);
    if (res != 0) {
        size_t len = 0;
        const char* em = lua_tolstring(L, -1, &len);
        std::string msg = em ? std::string(em, len) : "load error";
        lua_pop(L, 1);
        lua_remove(L, envIdx);
        luaL_error(L, "%s", msg.c_str()); return 0;
    }
    Closure* cl = clvalue(luaA_toobject(L, -1));
    mark_executor_proto(cl->l.p);
    lua_remove(L, envIdx);
    return 1;
}

void register_filesystem(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"readfile", l_readfile},
        {"writefile", l_writefile},
        {"appendfile", l_appendfile},
        {"delfile", l_delfile},
        {"isfile", l_isfile},
        {"isfolder", l_isfolder},
        {"makefolder", l_makefolder},
        {"delfolder", l_delfolder},
        {"listfiles", l_listfiles},
        {"getcustomasset", l_getcustomasset},
        {"loadfile", l_loadfile},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

}
