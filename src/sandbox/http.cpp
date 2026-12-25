#include "internal.hpp"
#include <windows.h>
#include <winhttp.h>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace rbxexec {

static std::string header_lookup(const std::wstring& headers, const std::wstring& key) {
    std::wstring lower = headers;
    for (auto& ch : lower) ch = towlower(ch);
    std::wstring lk = key;
    for (auto& ch : lk) ch = towlower(ch);
    size_t pos = lower.find(lk);
    if (pos == std::wstring::npos) return "";
    size_t start = pos + lk.size();
    while (start < headers.size() && (headers[start] == L':' || headers[start] == L' ')) start++;
    size_t end = headers.find(L"\r\n", start);
    if (end == std::wstring::npos) end = headers.size();
    std::wstring val = headers.substr(start, end - start);
    return wide_to_utf8(val);
}

static int l_request(lua_State* L) {
    if (!lua_istable(L, 1)) luaL_typeerror(L, 1, "table");
    lua_getfield(L, 1, "Url");
    if (!lua_isstring(L, -1)) { luaL_error(L, "request: Url is required"); return 0; }
    std::string url = lua_tostring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 1, "Method");
    std::string method = lua_isstring(L, -1) ? lua_tostring(L, -1) : "GET";
    lua_pop(L, 1);

    lua_getfield(L, 1, "Body");
    std::string body;
    if (lua_isstring(L, -1)) {
        size_t len = 0;
        const char* s = lua_tolstring(L, -1, &len);
        body.assign(s, len);
    }
    lua_pop(L, 1);

    std::vector<std::pair<std::string, std::string>> headers;
    lua_getfield(L, 1, "Headers");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        while (lua_next(L, -2) != 0) {
            std::string k = lua_isstring(L, -2) ? lua_tostring(L, -2) : "";
            std::string v = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
            headers.emplace_back(k, v);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    std::wstring wurl = utf8_to_wide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[4096] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4095;
    uc.dwSchemeLength = (DWORD)-1;
    bool parsed = WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) != 0;
    if (!parsed) {
        // try prefixing https
        std::wstring fixed = L"https://" + wurl;
        parsed = WinHttpCrackUrl(fixed.c_str(), 0, 0, &uc) != 0;
    }

    lua_newtable(L);
    if (!parsed) {
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "Success");
        lua_pushstring(L, "invalid url");
        lua_setfield(L, -2, "StatusMessage");
        lua_pushstring(L, "");
        lua_setfield(L, -2, "Body");
        return 1;
    }

    HINTERNET hSession = WinHttpOpen(L"rbxexec/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConnect = nullptr, hRequest = nullptr;
    if (hSession) {
        hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    }
    bool success = false;
    std::string respBody;
    DWORD statusCode = 0;
    std::string statusText;
    std::string respHeaders;
    if (hConnect) {
        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        std::wstring wmethod = utf8_to_wide(method);
        hRequest = WinHttpOpenRequest(hConnect, wmethod.c_str(), path, nullptr,
                                      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    }
    if (hRequest) {
        std::wstring hdrs;
        for (auto& h : headers) {
            hdrs += utf8_to_wide(h.first) + L": " + utf8_to_wide(h.second) + L"\r\n";
        }
        BOOL sent = WinHttpSendRequest(hRequest,
                                       hdrs.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdrs.c_str(),
                                       hdrs.empty() ? 0 : (DWORD)-1L,
                                       body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(),
                                       (DWORD)body.size(), (DWORD)body.size(), 0);
        if (sent && WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
            wchar_t reason[256] = {};
            DWORD reasonLen = sizeof(reason);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_TEXT, WINHTTP_HEADER_NAME_BY_INDEX,
                                    reason, &reasonLen, WINHTTP_NO_HEADER_INDEX)) {
                statusText = wide_to_utf8(reason);
            }
            DWORD hdrSize = 0;
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                                &hdrSize, WINHTTP_NO_HEADER_INDEX);
            if (hdrSize > 0) {
                std::vector<wchar_t> hbuf(hdrSize / sizeof(wchar_t) + 1, 0);
                if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                        WINHTTP_HEADER_NAME_BY_INDEX, hbuf.data(),
                                        &hdrSize, WINHTTP_NO_HEADER_INDEX)) {
                    respHeaders = wide_to_utf8(std::wstring(hbuf.data()));
                }
            }
            DWORD avail = 0;
            do {
                avail = 0;
                WinHttpQueryDataAvailable(hRequest, &avail);
                if (avail > 0) {
                    std::string chunk(avail, '\0');
                    DWORD read = 0;
                    if (WinHttpReadData(hRequest, chunk.data(), avail, &read)) {
                        chunk.resize(read);
                        respBody += chunk;
                    }
                }
            } while (avail > 0);
            success = statusCode >= 200 && statusCode < 300;
        }
    }
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    if (hSession) WinHttpCloseHandle(hSession);

    lua_pushboolean(L, success ? 1 : 0);
    lua_setfield(L, -2, "Success");
    lua_pushinteger(L, (int)statusCode);
    lua_setfield(L, -2, "StatusCode");
    lua_pushlstring(L, statusText.data(), statusText.size());
    lua_setfield(L, -2, "StatusMessage");
    lua_pushlstring(L, respBody.data(), respBody.size());
    lua_setfield(L, -2, "Body");
    lua_newtable(L);
    {
        size_t pos = 0;
        while (pos < respHeaders.size()) {
            size_t eol = respHeaders.find("\r\n", pos);
            if (eol == std::string::npos) eol = respHeaders.size();
            std::string line = respHeaders.substr(pos, eol - pos);
            size_t colon = line.find(':');
            if (colon != std::string::npos) {
                std::string k = line.substr(0, colon);
                std::string v = line.substr(colon + 1);
                while (!v.empty() && (v[0] == ' ' || v[0] == '\t')) v.erase(0, 1);
                lua_pushlstring(L, k.data(), k.size());
                lua_pushlstring(L, v.data(), v.size());
                lua_settable(L, -3);
            }
            pos = eol + 2;
        }
    }
    lua_setfield(L, -2, "Headers");
    return 1;
}

void register_http(lua_State* L, Runtime*) {
    lua_pushcclosurek(L, l_request, "request", 0, nullptr);
    lua_setglobal(L, "request");
}

}
