#include "internal.hpp"
#include <cstring>

namespace rbxexec {

std::string base64_encode(const std::string& in);
std::string base64_decode(const std::string& in, bool& ok);
std::string lz4_compress_block(const std::string& in);
bool lz4_decompress_block(const std::string& in, std::string& out);

static int l_base64encode(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    std::string in(s, len);
    std::string out = base64_encode(in);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

static int l_base64decode(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    bool ok = false;
    std::string out = base64_decode(std::string(s, len), ok);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

static int l_lz4compress(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    std::string in(s, len);
    std::string block = lz4_compress_block(in);
    std::string out;
    uint32_t sz = (uint32_t)in.size();
    out.append((const char*)&sz, 4);
    out.append(block);
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

static int l_lz4decompress(lua_State* L) {
    size_t len = 0;
    const char* s = luaL_checklstring(L, 1, &len);
    if (len < 4) { luaL_error(L, "invalid lz4 data"); return 0; }
    uint32_t outSize = 0;
    memcpy(&outSize, s, 4);
    std::string out;
    if (!lz4_decompress_block(std::string(s + 4, len - 4), out)) {
        luaL_error(L, "lz4 decompression failed"); return 0;
    }
    lua_pushlstring(L, out.data(), out.size());
    return 1;
}

void register_encoding(lua_State* L, Runtime*) {
    struct Entry { const char* n; lua_CFunction f; };
    Entry fns[] = {
        {"base64encode", l_base64encode},
        {"base64decode", l_base64decode},
        {"lz4compress", l_lz4compress},
        {"lz4decompress", l_lz4decompress},
    };
    for (auto& e : fns) {
        lua_pushcclosurek(L, e.f, e.n, 0, nullptr);
        lua_setglobal(L, e.n);
    }
}

}
