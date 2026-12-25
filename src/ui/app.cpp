#include "ui/app.hpp"
#include "rbxexec/sandbox.hpp"
#include "rbxexec/process.hpp"
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <string>
#include <vector>

using namespace Microsoft::WRL;
using namespace rbxexec;

static const wchar_t* kClassName = L"RbxExecMainWindow";

static D2D1_COLOR_F col(DWORD rgb) {
    return D2D1::ColorF(
        ((rgb >> 16) & 0xFF) / 255.f,
        ((rgb >> 8) & 0xFF) / 255.f,
        (rgb & 0xFF) / 255.f,
        1.f);
}

static D2D1_COLOR_F colA(DWORD rgb, float a) {
    D2D1_COLOR_F c = col(rgb);
    c.a = a;
    return c;
}

static D2D1_RECT_F rect(float x, float y, float w, float h) {
    return D2D1::RectF(x, y, x + w, y + h);
}

enum {
    ID_TIMER_CARET = 1
};

static const float kSidebarW = 260.f;
static const float kStatusH = 26.f;
static const float kTabStripH = 30.f;

App* g_app = nullptr;

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App* app = g_app;
    switch (msg) {
    case WM_PAINT:
        if (app) app->onPaint();
        return 0;
    case WM_SIZE:
        if (app) app->onResize(LOWORD(lParam), HIWORD(lParam));
        return 0;
    case WM_CHAR:
        if (app) app->onChar((wchar_t)wParam);
        return 0;
    case WM_KEYDOWN:
        if (app) app->onKeyDown((UINT)wParam);
        return 0;
    case WM_LBUTTONDOWN:
        if (app) app->onMouseDown((short)LOWORD(lParam), (short)HIWORD(lParam));
        return 0;
    case WM_MOUSEMOVE:
        if (app) app->onMouseMove((short)LOWORD(lParam), (short)HIWORD(lParam));
        return 0;
    case WM_LBUTTONUP:
        if (app) app->onMouseUp((short)LOWORD(lParam), (short)HIWORD(lParam));
        return 0;
    case WM_MOUSEWHEEL:
        if (app) app->onMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    case WM_TIMER:
        if (app) app->onTimer();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool App::init(HINSTANCE hInst) {
    m_hInst = hInst;
    g_app = this;

    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&m_d2dFactory));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(m_dwriteFactory.GetAddressOf()));

    m_uiFormat = nullptr;
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      13.f, L"en-us", &m_uiFormat);
    m_dwriteFactory->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      13.f, L"en-us", &m_monoFormat);
    m_dwriteFactory->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      13.f, L"en-us", &m_monoNumFormat);
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      11.f, L"en-us", &m_smallFormat);
    m_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      13.f, L"en-us", &m_titleFormat);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = m_hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(0, kClassName, L"rbxexec", WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1280, 800,
                             nullptr, nullptr, m_hInst, nullptr);
    if (!m_hwnd) return false;

    m_tabs.push_back({L"Script 1", L""});
    m_sandbox = std::make_unique<Sandbox>();
    m_sandbox->setOutput([this](const std::string& s) {
        std::wstring w = std::wstring(s.begin(), s.end());
        m_output += w;
        m_showOutput = true;
        if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
    });

    ShowWindow(m_hwnd, SW_SHOW);
    UpdateWindow(m_hwnd);
    SetTimer(m_hwnd, ID_TIMER_CARET, 500, nullptr);
    return true;
}

int App::run() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

void App::onResize(UINT w, UINT h) {
    m_width = w;
    m_height = h;
    if (m_rt) m_rt->Resize(D2D1::SizeU(w, h));
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::createDeviceResources() {
    if (m_rt) return;
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
    m_d2dFactory->CreateHwndRenderTarget(D2D1::RenderTargetProperties(),
                                          D2D1::HwndRenderTargetProperties(m_hwnd, size), &m_rt);
    if (m_rt) m_rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), &m_brush);
}

void App::releaseDeviceResources() {
    m_brush.Reset();
    m_rt.Reset();
}

void App::onPaint() {
    PAINTSTRUCT ps{};
    BeginPaint(m_hwnd, &ps);
    createDeviceResources();
    if (m_rt) {
        m_rt->BeginDraw();
        m_rt->SetTransform(D2D1::Matrix3x2F::Identity());
        drawUI();
        HRESULT hr = m_rt->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) {
            releaseDeviceResources();
        }
    }
    EndPaint(m_hwnd, &ps);
}

static void fillRect(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float x, float y, float w, float h, D2D1_COLOR_F c) {
    brush->SetColor(c);
    rt->FillRectangle(rect(x, y, w, h), brush);
}

static void drawText(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
                     const ComPtr<IDWriteTextFormat>& fmt,
                     const std::wstring& text, float x, float y, float w, float h, D2D1_COLOR_F c) {
    brush->SetColor(c);
    rt->DrawTextW(text.c_str(), (UINT32)text.size(), fmt.Get(), rect(x, y, w, h), brush,
                  D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void App::drawUI() {
    // background
    fillRect(m_rt.Get(), m_brush.Get(), 0, 0, (float)m_width, (float)m_height, col(0xF4F1EB));

    drawSidebar();
    drawEditor();
    drawStatusBar();
    drawPill();
    if (m_showOutput) drawOutput();
}

void App::drawSidebar() {
    float w = kSidebarW;
    fillRect(m_rt.Get(), m_brush.Get(), 0, 0, w, (float)m_height - kStatusH, col(0xEFEBE3));
    fillRect(m_rt.Get(), m_brush.Get(), w - 1, 0, 1, (float)m_height, col(0xDDD8CE));

    drawText(m_rt.Get(), m_brush.Get(), m_titleFormat, L"Explorer", 16, 14, 120, 22, col(0x2A2823));
    // count badge
    fillRect(m_rt.Get(), m_brush.Get(), 92, 16, 22, 18, col(0xE2DDD2));
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, std::to_wstring(m_tabs.size()), 99, 18, 20, 16, col(0x6B6558));

    // pill Workspace / Autoexec
    fillRect(m_rt.Get(), m_brush.Get(), 16, 46, 106, 24, col(0xE4DFD4));
    fillRect(m_rt.Get(), m_brush.Get(), 16, 46, 53, 24, col(0xFFFFFF));
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, L"Workspace", 24, 51, 46, 16, col(0x2A2823));
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, L"Autoexec", 78, 51, 46, 16, col(0x7A7468));

    // filter box
    fillRect(m_rt.Get(), m_brush.Get(), 16, 80, w - 32, 26, col(0xFFFFFF));
    std::wstring filterText = m_filter.empty() ? L"Filter scripts..." : m_filter;
    drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, filterText, 24, 84, w - 48, 20,
             m_filter.empty() ? col(0x9A9385) : col(0x2A2823));

    // folder tree
    drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, L"v  tabs", 20, 122, 120, 20, col(0x5B564C));
    float y = 148;
    for (size_t i = 0; i < m_tabs.size(); i++) {
        bool active = (int)i == m_activeTab;
        if (active) {
            fillRect(m_rt.Get(), m_brush.Get(), 12, y - 3, w - 24, 26, colA(0x4F46E5, 0.10f));
        }
        drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, m_tabs[i].name, 34, y, w - 60, 20,
                 active ? col(0x2A2823) : col(0x5B564C));
        if (active) {
            fillRect(m_rt.Get(), m_brush.Get(), 24, y + 7, 4, 4, col(0x4F46E5));
        }
        y += 28;
    }
}

void App::drawEditor() {
    float sx = kSidebarW;
    float ew = (float)m_width - sx;
    float eh = (float)m_height - kStatusH;

    // tab strip
    fillRect(m_rt.Get(), m_brush.Get(), sx, 0, ew, kTabStripH, col(0xECE8DF));
    std::wstring tabName = m_tabs.empty() ? L"" : m_tabs[m_activeTab].name;
    fillRect(m_rt.Get(), m_brush.Get(), sx, 0, 120, kTabStripH, col(0xF4F1EB));
    fillRect(m_rt.Get(), m_brush.Get(), sx, kTabStripH - 2, 120, 2, col(0x4F46E5));
    drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, tabName, sx + 14, 7, 100, 20, col(0x2A2823));
    drawText(m_rt.Get(), m_brush.Get(), m_titleFormat, L"+", sx + 130, 5, 24, 22, col(0x5B564C));

    // editor backdrop
    fillRect(m_rt.Get(), m_brush.Get(), sx, kTabStripH, ew, eh - kTabStripH, col(0xF4F1EB));

    if (m_tabs.empty()) return;
    const std::wstring& content = m_tabs[m_activeTab].content;

    // split lines
    std::vector<std::wstring> lines;
    {
        size_t start = 0;
        for (size_t i = 0; i <= content.size(); i++) {
            if (i == content.size() || content[i] == L'\n') {
                lines.push_back(content.substr(start, i - start));
                start = i + 1;
            }
        }
    }
    if (lines.empty()) lines.push_back(L"");

    // find caret line/col
    int caretLine = 0, caretCol = 0;
    {
        int pos = 0;
        for (size_t i = 0; i < lines.size(); i++) {
            if (m_caret <= pos + (int)lines[i].size()) {
                caretLine = (int)i;
                caretCol = m_caret - pos;
                break;
            }
            pos += (int)lines[i].size() + 1;
        }
        if (m_caret >= (int)content.size() && !lines.empty()) {
            caretLine = (int)lines.size() - 1;
            caretCol = (int)lines.back().size();
        }
    }

    float lineH = 20.f;
    float gutterW = 46.f;
    float top = kTabStripH + 8.f;
    float scrollY = 0.f;
    (void)scrollY;

    for (size_t i = 0; i < lines.size(); i++) {
        float y = top + (float)i * lineH - m_scroll;
        if (y + lineH < kTabStripH || y > eh) continue;
        if ((int)i == caretLine) {
            fillRect(m_rt.Get(), m_brush.Get(), sx, y, ew, lineH, colA(0x4F46E5, 0.06f));
        }
        // line numbers
        std::wstring num = std::to_wstring(i + 1);
        drawText(m_rt.Get(), m_brush.Get(), m_monoNumFormat, num, sx + 8, y, gutterW - 12, lineH,
                 (int)i == caretLine ? col(0x4F46E5) : col(0xB3AC9E));
        // code text
        std::wstring disp = lines[i];
        drawText(m_rt.Get(), m_brush.Get(), m_monoFormat, disp, sx + gutterW, y, ew - gutterW - 4, lineH, col(0x2A2823));
    }

    // caret
    if (m_focus == FocusTarget::Editor && m_caretVisible) {
        float cx = sx + gutterW + (float)caretCol * 7.8f + 1.f;
        float cy = top + (float)caretLine * lineH - m_scroll;
        fillRect(m_rt.Get(), m_brush.Get(), cx, cy + 1, 1.5f, lineH - 2, col(0x4F46E5));
    }
}

void App::drawStatusBar() {
    float y = (float)m_height - kStatusH;
    fillRect(m_rt.Get(), m_brush.Get(), 0, y, (float)m_width, kStatusH, col(0xE9E4DA));
    fillRect(m_rt.Get(), m_brush.Get(), 0, y, (float)m_width, 1, col(0xD6D0C4));

    const std::wstring& content = m_tabs.empty() ? L"" : m_tabs[m_activeTab].content;
    int line = 1, colIdx = 1;
    for (int i = 0; i < m_caret && i < (int)content.size(); i++) {
        if (content[i] == L'\n') { line++; colIdx = 1; }
        else colIdx++;
    }
    int lineCount = 1;
    for (wchar_t c : content) if (c == L'\n') lineCount++;

    std::wstring name = m_tabs.empty() ? L"" : m_tabs[m_activeTab].name;
    std::wstring left = name + L"  |  Lua  Ln " + std::to_wstring(line) + L", Col " + std::to_wstring(colIdx) +
                        L"  |  " + std::to_wstring(lineCount) + L" line" + (lineCount == 1 ? L"" : L"s") +
                        L"  |  " + std::to_wstring(content.size()) + L" B  |  Spaces: 2  |  UTF-8  |  LF";
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, left, 12, y + 5, (float)m_width - 320, 18, col(0x6B6558));
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, m_status, (float)m_width - 300, y + 5, 290, 18,
             m_attached ? col(0x15803D) : col(0x9A3412));
}

void App::drawPill() {
    if (m_tabs.empty()) return;
    float pillW = 236.f;
    float pillH = 44.f;
    float x = (float)m_width - pillW - 18.f;
    float y = (float)m_height - kStatusH - pillH - 14.f;

    // shadow
    fillRect(m_rt.Get(), m_brush.Get(), x + 2, y + 3, pillW, pillH, colA(0x000000, 0.10f));
    fillRect(m_rt.Get(), m_brush.Get(), x, y, pillW, pillH, col(0xFFFFFF));
    // border effect
    fillRect(m_rt.Get(), m_brush.Get(), x, y, pillW, 1, col(0xDDD8CE));
    fillRect(m_rt.Get(), m_brush.Get(), x, y + pillH - 1, pillW, 1, col(0xDDD8CE));
    fillRect(m_rt.Get(), m_brush.Get(), x, y, 1, pillH, col(0xDDD8CE));
    fillRect(m_rt.Get(), m_brush.Get(), x + pillW - 1, y, 1, pillH, col(0xDDD8CE));

    static const wchar_t* glyphs[6] = {L">", L"X", L"[]", L"O", L"@", L"!"};
    for (int i = 0; i < 6; i++) {
        D2D1_RECT_F r = pillButtonRect(i, rect(x, y, pillW, pillH));
        float cx = (r.left + r.right) * 0.5f;
        float cy = (r.top + r.bottom) * 0.5f;
        fillRect(m_rt.Get(), m_brush.Get(), cx - 15, cy - 15, 30, 30, col(0xF1EEE7));
        drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, glyphs[i], cx - 7, cy - 10, 20, 20, col(0x3B3730));
    }
}

D2D1_RECT_F App::pillButtonRect(int i, D2D1_RECT_F pill) {
    float innerX = pill.left + 14.f;
    float w = 30.f, gap = 5.f;
    float x = innerX + (float)i * (w + gap);
    float cy = (pill.top + pill.bottom) * 0.5f;
    return D2D1::RectF(x, cy - 15.f, x + w, cy + 15.f);
}

int App::pillButtonAt(int x, int y, D2D1_RECT_F pill) {
    for (int i = 0; i < 6; i++) {
        D2D1_RECT_F r = pillButtonRect(i, pill);
        if (x >= r.left - 2 && x <= r.right + 2 && y >= r.top - 4 && y <= r.bottom + 4) return i;
    }
    return -1;
}

void App::drawOutput() {
    float oh = 140.f;
    float y = (float)m_height - kStatusH - oh;
    fillRect(m_rt.Get(), m_brush.Get(), kSidebarW, y, (float)m_width - kSidebarW, oh, col(0x1E1B16));
    std::wstring out = m_output;
    if (out.size() > 2000) out = out.substr(out.size() - 2000);
    drawText(m_rt.Get(), m_brush.Get(), m_monoFormat, out, kSidebarW + 12, y + 8, (float)m_width - kSidebarW - 24, oh - 12, col(0xE8E2D5));
}

void App::runActiveScript() {
    if (m_tabs.empty()) return;
    std::string src;
    const std::wstring& w = m_tabs[m_activeTab].content;
    src.reserve(w.size());
    for (wchar_t ch : w) src.push_back(ch < 128 ? (char)ch : '?');
    std::string err;
    m_output.clear();
    bool ok = m_sandbox->run(src, "Script", err);
    if (!ok) {
        m_output += L"[error] ";
        m_output.append(err.begin(), err.end());
        m_output += L"\n";
    }
    m_showOutput = true;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::attachRoblox() {
    ProcessInfo info = findRoblox();
    if (info.pid && info.alive) {
        m_attached = true;
        m_attachedPid = info.pid;
        setStatus(L"Attached (PID " + std::to_wstring(info.pid) + L")");
        m_output += L"[info] attached to RobloxPlayerBeta PID " + std::to_wstring(info.pid) + L"\n";
    } else {
        m_attached = false;
        m_attachedPid = 0;
        setStatus(L"Not attached");
        m_output += L"[warn] RobloxPlayerBeta.exe not running\n";
    }
    m_showOutput = true;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::killRoblox() {
    if (rbxexec::killRoblox()) {
        m_attached = false;
        m_attachedPid = 0;
        setStatus(L"Roblox process terminated");
        m_output += L"[info] terminated RobloxPlayerBeta.exe\n";
    } else {
        setStatus(L"Kill failed");
        m_output += L"[warn] could not kill Roblox process\n";
    }
    m_showOutput = true;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::openFile() {
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = m_hwnd;
    ofn.lpstrFilter = L"Luau Scripts (*.lua;*.luau)\0*.lua;*.luau\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) {
        HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD sz = GetFileSize(h, nullptr);
            std::string buf(sz, '\0');
            DWORD read = 0;
            ReadFile(h, buf.data(), sz, &read, nullptr);
            CloseHandle(h);
            buf.resize(read);
            std::wstring w(buf.begin(), buf.end());
            std::wstring name = path;
            size_t slash = name.find_last_of(L"\\/");
            if (slash != std::wstring::npos) name = name.substr(slash + 1);
            m_tabs.push_back({name, w});
            m_activeTab = (int)m_tabs.size() - 1;
            m_caret = (int)w.size();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }
}

void App::copyScript() {
    if (m_tabs.empty()) return;
    const std::wstring& w = m_tabs[m_activeTab].content;
    if (OpenClipboard(m_hwnd)) {
        EmptyClipboard();
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
        if (h) {
            wchar_t* dst = (wchar_t*)GlobalLock(h);
            memcpy(dst, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        }
        CloseClipboard();
    }
    setStatus(L"Copied to clipboard");
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::deleteScript() {
    if (m_tabs.empty()) return;
    m_tabs.erase(m_tabs.begin() + m_activeTab);
    if (m_tabs.empty()) m_tabs.push_back({L"Script 1", L""});
    if (m_activeTab >= (int)m_tabs.size()) m_activeTab = (int)m_tabs.size() - 1;
    m_caret = (int)m_tabs[m_activeTab].content.size();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::addTab() {
    m_tabs.push_back({L"Script " + std::to_wstring(m_tabs.size() + 1), L""});
    m_activeTab = (int)m_tabs.size() - 1;
    m_caret = 0;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::setStatus(const std::wstring& s) {
    m_status = s;
}

void App::onChar(wchar_t ch) {
    if (m_tabs.empty()) return;
    if (m_focus == FocusTarget::Filter) {
        if (ch == L'\b') { if (!m_filter.empty()) m_filter.pop_back(); }
        else if (ch >= 32) m_filter.push_back(ch);
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return;
    }
    if (m_focus != FocusTarget::Editor) return;
    std::wstring& content = m_tabs[m_activeTab].content;
    if (ch == L'\b') {
        if (m_caret > 0) { content.erase(m_caret - 1, 1); m_caret--; }
    } else if (ch == L'\r') {
    } else if (ch >= 32 || ch == L'\t') {
        if (ch == L'\t') { content.insert(m_caret, L"  "); m_caret += 2; }
        else { content.insert(m_caret, 1, ch); m_caret++; }
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::onKeyDown(UINT vk) {
    if (m_tabs.empty()) return;
    std::wstring& content = m_tabs[m_activeTab].content;
    if (m_focus != FocusTarget::Editor) return;
    switch (vk) {
    case VK_LEFT: if (m_caret > 0) m_caret--; break;
    case VK_RIGHT: if (m_caret < (int)content.size()) m_caret++; break;
    case VK_UP: {
        int p = m_caret;
        int nl = -1;
        for (int i = p - 1; i >= 0; i--) if (content[i] == L'\n') { nl = i; break; }
        if (nl >= 0) {
            int col = p - nl - 1;
            int pnl = -1;
            for (int i = nl - 1; i >= 0; i--) if (content[i] == L'\n') { pnl = i; break; }
            int lineStart = pnl + 1;
            int len = nl - lineStart;
            m_caret = lineStart + (col < len ? col : len);
        } else {
            m_caret = 0;
        }
        break;
    }
    case VK_DOWN: {
        int p = m_caret;
        int nl = -1;
        for (int i = p; i < (int)content.size(); i++) if (content[i] == L'\n') { nl = i; break; }
        if (nl >= 0) {
            int col = p - nl - 1;
            if (col < 0) col = 0;
            int lineStart = nl + 1;
            int nextNl = (int)content.size();
            for (int i = lineStart; i < (int)content.size(); i++) if (content[i] == L'\n') { nextNl = i; break; }
            int len = nextNl - lineStart;
            m_caret = lineStart + (col < len ? col : len);
        }
        break;
    }
    case VK_RETURN: {
        content.insert(m_caret, 1, L'\n');
        m_caret++;
        break;
    }
    case VK_F5: runActiveScript(); return;
    case VK_DELETE: if (m_caret < (int)content.size()) content.erase(m_caret, 1); break;
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::onMouseDown(int x, int y) {
    // tab strip plus button
    if (x > (int)kSidebarW && x < (int)kSidebarW + 150 && y < (int)kTabStripH) {
        if (x > (int)kSidebarW + 124) addTab();
        return;
    }
    if (x < (int)kSidebarW) {
        // filter box
        if (y >= 80 && y <= 106) { m_focus = FocusTarget::Filter; return; }
        // tab list
        int idx = (y - 148) / 28;
        if (y >= 145 && idx >= 0 && idx < (int)m_tabs.size()) {
            m_activeTab = idx;
            m_caret = (int)m_tabs[idx].content.size();
            m_focus = FocusTarget::Editor;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return;
    }
    // pill hit test
    if (!m_tabs.empty()) {
        float pillW = 236.f, pillH = 44.f;
        float px = (float)m_width - pillW - 18.f;
        float py = (float)m_height - kStatusH - pillH - 14.f;
        int btn = pillButtonAt(x, y, rect(px, py, pillW, pillH));
        if (btn >= 0) {
            switch (btn) {
            case 0: runActiveScript(); break;
            case 1: deleteScript(); break;
            case 2: copyScript(); break;
            case 3: openFile(); break;
            case 4: attachRoblox(); break;
            case 5: killRoblox(); break;
            }
            return;
        }
    }
    // editor click
    if (x > (int)kSidebarW && y > (int)kTabStripH && !m_tabs.empty()) {
        m_focus = FocusTarget::Editor;
        float gutterW = 46.f;
        int col = (int)((x - (kSidebarW + gutterW)) / 7.8f);
        int lineIdx = (int)((y - (kTabStripH + 8.f) + m_scroll) / 20.f);
        std::wstring& content = m_tabs[m_activeTab].content;
        if (col < 0) col = 0;
        int curLine = 0, pos = 0;
        for (int i = 0; i <= (int)content.size(); i++) {
            if (curLine == lineIdx) {
                int lineLen = 0;
                while (pos + lineLen < (int)content.size() && content[pos + lineLen] != L'\n') lineLen++;
                m_caret = pos + (col < lineLen ? col : lineLen);
                break;
            }
            if (i == (int)content.size()) break;
            if (content[i] == L'\n') { curLine++; pos = i + 1; }
        }
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void App::onMouseMove(int, int) {}
void App::onMouseUp(int, int) {}

void App::onMouseWheel(int delta) {
    m_scroll -= delta / 120.f * 40.f;
    if (m_scroll < 0) m_scroll = 0;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::onTimer() {
    m_caretVisible = !m_caretVisible;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}
