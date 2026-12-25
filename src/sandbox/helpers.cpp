#include "internal.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

namespace rbxexec {

static std::string to_hex(const unsigned char* data, size_t len) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; i++) {
        out[i * 2] = hex[data[i] >> 4];
        out[i * 2 + 1] = hex[data[i] & 0xF];
    }
    return out;
}

static std::string bcrypt_hash(const std::string& data, LPCWSTR alg) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    std::string result;
    if (BCryptOpenAlgorithmProvider(&hAlg, alg, nullptr, 0) != 0) return result;
    DWORD objLen = 0, cbData = 0, hashLen = 0;
    BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen), &cbData, 0);
    BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof(hashLen), &cbData, 0);
    std::vector<UCHAR> obj(objLen ? objLen : 1);
    std::vector<UCHAR> hash(hashLen ? hashLen : 1);
    if (BCryptCreateHash(hAlg, &hHash, obj.data(), objLen, nullptr, 0, 0) == 0) {
        BCryptHashData(hHash, (PUCHAR)data.data(), (ULONG)data.size(), 0);
        BCryptFinishHash(hHash, hash.data(), hashLen, 0);
        result = to_hex(hash.data(), hashLen);
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return result;
}

std::string sha384hex(const std::string& data) {
    return bcrypt_hash(data, BCRYPT_SHA384_ALGORITHM);
}

std::string sha256hex(const std::string& data) {
    return bcrypt_hash(data, BCRYPT_SHA256_ALGORITHM);
}

static const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(const std::string& in) {
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        unsigned int n = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) | (unsigned char)in[i + 2];
        out.push_back(kB64[(n >> 18) & 63]);
        out.push_back(kB64[(n >> 12) & 63]);
        out.push_back(kB64[(n >> 6) & 63]);
        out.push_back(kB64[n & 63]);
        i += 3;
    }
    if (i + 1 == in.size()) {
        unsigned int n = (unsigned char)in[i] << 16;
        out.push_back(kB64[(n >> 18) & 63]);
        out.push_back(kB64[(n >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == in.size()) {
        unsigned int n = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8);
        out.push_back(kB64[(n >> 18) & 63]);
        out.push_back(kB64[(n >> 12) & 63]);
        out.push_back(kB64[(n >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

static int b64val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

std::string base64_decode(const std::string& in, bool& ok) {
    ok = true;
    std::string out;
    int buf = 0, bits = 0;
    for (char c : in) {
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') continue;
        if (c == '=') break;
        int v = b64val(c);
        if (v < 0) { ok = false; return out; }
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back((char)((buf >> bits) & 0xFF));
        }
    }
    return out;
}

// minimal LZ4 block format compressor (literal-only runs are valid LZ4 blocks)
static void put_len(std::string& out, size_t len) {
    while (len >= 255) { out.push_back((char)255); len -= 255; }
    out.push_back((char)len);
}

static void push_literals(std::string& out, const char* data, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        size_t chunk = std::min<size_t>(len - pos, 0x7FFFFF0);
        if (chunk < 15) {
            out.push_back((char)(chunk << 4));
        } else {
            out.push_back((char)0xF0);
            put_len(out, chunk - 15);
        }
        out.append(data + pos, chunk);
        pos += chunk;
    }
}

static void lz4_decompress_block_raw(const char* src, size_t srcLen, std::string& out, bool& ok) {
    ok = true;
    size_t ip = 0;
    while (ip < srcLen) {
        unsigned token = (unsigned char)src[ip++];
        size_t litLen = token >> 4;
        if (litLen == 15) {
            unsigned char b;
            do {
                if (ip >= srcLen) { ok = false; return; }
                b = (unsigned char)src[ip++];
                litLen += b;
            } while (b == 255);
        }
        if (ip + litLen > srcLen) { ok = false; return; }
        out.append(src + ip, litLen);
        ip += litLen;
        if (ip >= srcLen) break;
        if (ip + 2 > srcLen) { ok = false; return; }
        unsigned short offset = (unsigned char)src[ip] | ((unsigned char)src[ip + 1] << 8);
        ip += 2;
        size_t matchLen = token & 0x0F;
        if (matchLen == 15) {
            unsigned char b;
            do {
                if (ip >= srcLen) { ok = false; return; }
                b = (unsigned char)src[ip++];
                matchLen += b;
            } while (b == 255);
        }
        matchLen += 4;
        if (offset == 0 || offset > out.size()) { ok = false; return; }
        size_t start = out.size() - offset;
        for (size_t i = 0; i < matchLen; i++) out.push_back(out[start + i]);
    }
}

std::string lz4_compress_block(const std::string& in) {
    std::string out;
    if (!in.empty()) push_literals(out, in.data(), in.size());
    return out;
}

bool lz4_decompress_block(const std::string& in, std::string& out) {
    bool ok = true;
    out.clear();
    lz4_decompress_block_raw(in.data(), in.size(), out, ok);
    return ok;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

int get_identity(lua_State* L) {
    int id = 8;
    void* p = lua_getthreaddata(lua_mainthread(L));
    if (p) id = (int)(uintptr_t)p - 1;
    return id;
}

void set_identity(lua_State* L, int id) {
    lua_setthreaddata(lua_mainthread(L), (void*)(uintptr_t)(id + 1));
}

}

// ---------- lua-facing helpers ----------

namespace rbxexec {

extern const char* kExecutorTag; // defined here as unique address

const char* kExecutorTag = "rbxexec.executor.tag";

static void collect_nested(Proto* p, std::vector<Proto*>& out) {
    if (!p) return;
    out.push_back(p);
    for (int i = 0; i < p->sizep; i++) collect_nested(p->p[i], out);
}

void mark_executor_proto(Proto* p) {
    if (!p) return;
    std::vector<Proto*> all;
    collect_nested(p, all);
    for (Proto* q : all) q->userdata = (void*)kExecutorTag;
}

bool is_executor_closure(Closure* c) {
    if (!c) return false;
    if (c->isC) return true;
    return c->l.p && c->l.p->userdata == (void*)kExecutorTag;
}

std::string closure_hash(Closure* c) {
    if (!c) return "";
    std::string buf;
    if (c->isC) {
        char tmp[32];
        snprintf(tmp, sizeof(tmp), "C:%p", (void*)c->c.f);
        buf = tmp;
    } else {
        Proto* p = c->l.p;
        if (p && p->code) {
            buf.assign((const char*)p->code, sizeof(Instruction) * (size_t)p->sizecode);
        }
        for (int i = 0; i < p->sizek; i++) {
            const TValue* k = &p->k[i];
            buf.push_back((char)k->tt);
            if (ttisnumber(k)) buf.append((const char*)&k->value.n, sizeof(double));
            else if (ttisstring(k) && k->value.gc) {
                TString* s = tsvalue(k);
                buf.append((const char*)getstr(s), s->len);
            }
        }
    }
    return sha384hex(buf);
}

int store_value(lua_State* L, int idx) {
    return lua_ref(L, idx);
}

}
