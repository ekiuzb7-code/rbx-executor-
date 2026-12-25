#include "ui/app.hpp"
#include "rbxexec/sandbox.hpp"
#include "rbxexec/process.hpp"
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <cwctype>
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

static const float kSidebarW = 285.f;
static const float kStatusH = 28.f;
static const float kTabStripH = 46.f;
static const float kLineH = 28.f;
static const float kGutterW = 58.f;
static const float kCharW = 7.8f;
static const float kEditorTop = kTabStripH + 14.f;
static const float kTreeTop = 158.f;
static const float kTreeRowH = 32.f;
static const float kPillW = 314.f;
static const float kPillH = 62.f;
static const float kPillMarginR = 18.f;
static const float kPillMarginB = 14.f;

static const DWORD kAccent = 0x6366F1;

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

static void fillRect(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float x, float y, float w, float h, D2D1_COLOR_F c) {
    brush->SetColor(c);
    rt->FillRectangle(rect(x, y, w, h), brush);
}

static void fillRound(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float x, float y, float w, float h, float rx, float ry, D2D1_COLOR_F c) {
    brush->SetColor(c);
    rt->FillRoundedRectangle(D2D1::RoundedRect(rect(x, y, w, h), rx, ry), brush);
}

static void strokeRound(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float x, float y, float w, float h, float rx, float ry, D2D1_COLOR_F c, float sw) {
    brush->SetColor(c);
    rt->DrawRoundedRectangle(D2D1::RoundedRect(rect(x, y, w, h), rx, ry), brush, sw);
}

static void strokeRect(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float x, float y, float w, float h, D2D1_COLOR_F c, float sw) {
    brush->SetColor(c);
    rt->DrawRectangle(rect(x, y, w, h), brush, sw);
}

static void drawLine(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float x1, float y1, float x2, float y2, D2D1_COLOR_F c, float sw) {
    brush->SetColor(c);
    rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush, sw);
}

static void drawText(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
                     const ComPtr<IDWriteTextFormat>& fmt,
                     const std::wstring& text, float x, float y, float w, float h, D2D1_COLOR_F c) {
    brush->SetColor(c);
    rt->DrawTextW(text.c_str(), (UINT32)text.size(), fmt.Get(), rect(x, y, w, h), brush,
                  D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

static float textWidth(IDWriteFactory* dw, const ComPtr<IDWriteTextFormat>& fmt, const std::wstring& s) {
    if (!dw || s.empty()) return 0.f;
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt.Get(), 4096.f, 128.f, &layout)))
        return 0.f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}

static D2D1_RECT_F pillRectFor(float width, float height) {
    return rect(width - kPillW - kPillMarginR, height - kStatusH - kPillH - kPillMarginB, kPillW, kPillH);
}

static std::vector<int> filteredTabs(const std::vector<ScriptTab>& tabs, const std::wstring& filter) {
    std::vector<int> out;
    std::wstring needle;
    needle.reserve(filter.size());
    for (wchar_t ch : filter) needle.push_back((wchar_t)towlower(ch));
    for (int i = 0; i < (int)tabs.size(); i++) {
        if (needle.empty()) { out.push_back(i); continue; }
        std::wstring hay;
        hay.reserve(tabs[i].name.size());
        for (wchar_t ch : tabs[i].name) hay.push_back((wchar_t)towlower(ch));
        if (hay.find(needle) != std::wstring::npos) out.push_back(i);
    }
    return out;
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
    m_dwriteFactory->CreateTextFormat(L"Segoe MDL2 Assets", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                      12.f, L"en-us", &m_iconFormat);

    auto noWrap = [](const ComPtr<IDWriteTextFormat>& fmt) {
        if (fmt) fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    noWrap(m_uiFormat);
    noWrap(m_monoFormat);
    noWrap(m_monoNumFormat);
    noWrap(m_smallFormat);
    noWrap(m_titleFormat);
    noWrap(m_iconFormat);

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

void App::drawUI() {
    fillRect(m_rt.Get(), m_brush.Get(), 0, 0, (float)m_width, (float)m_height, col(0x131418));
    drawSidebar();
    drawEditor();
    if (m_showOutput) drawOutput();
    drawStatusBar();
    drawPill();
}

void App::drawSidebar() {
    float w = kSidebarW;
    float h = (float)m_height - kStatusH;
    fillRect(m_rt.Get(), m_brush.Get(), 0, 0, w, h, col(0x1A1C21));
    fillRect(m_rt.Get(), m_brush.Get(), w - 1, 0, 1, h, col(0x2A2D35));

    // header
    std::wstring title = L"Explorer";
    drawText(m_rt.Get(), m_brush.Get(), m_titleFormat, title, 16, 14, 120, 22, col(0xECEEF3));
    float tw = textWidth(m_dwriteFactory.Get(), m_titleFormat, title);
    std::wstring count = std::to_wstring(m_tabs.size());
    float cw = textWidth(m_dwriteFactory.Get(), m_smallFormat, count);
    float badgeW = (cw + 14.f < 24.f) ? 24.f : cw + 14.f;
    float bx = 16.f + tw + 9.f;
    fillRound(m_rt.Get(), m_brush.Get(), bx, 17.f, badgeW, 18.f, 9.f, 9.f, col(0x2A2E38));
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, count, bx + (badgeW - cw) * 0.5f, 19.f, cw + 4.f, 16.f, col(0xA7AEBE));

    // Workspace / Autoexec toggle
    fillRound(m_rt.Get(), m_brush.Get(), 16, 50, 168, 28, 14, 14, col(0x22252C));
    strokeRound(m_rt.Get(), m_brush.Get(), 16, 50, 168, 28, 14, 14, col(0x323641), 1.f);
    for (int i = 0; i < 2; i++) {
        bool active = (m_segMode == i);
        float sx = 18.f + i * 82.f;
        if (active) fillRound(m_rt.Get(), m_brush.Get(), sx, 52.f, 82.f, 24.f, 12.f, 12.f, col(0x363B4A));
        std::wstring label = i == 0 ? L"Workspace" : L"Autoexec";
        float lw = textWidth(m_dwriteFactory.Get(), m_smallFormat, label);
        drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, label, sx + (82.f - lw) * 0.5f, 56.f, lw + 6.f, 16.f,
                 active ? col(0xF1F3F7) : col(0x7E8596));
    }

    // filter field
    bool filterFocus = (m_focus == FocusTarget::Filter);
    float fx = 16.f, fy = 90.f, fw = w - 32.f, fh = 32.f;
    fillRound(m_rt.Get(), m_brush.Get(), fx, fy, fw, fh, 8.f, 8.f, col(0x23262D));
    strokeRound(m_rt.Get(), m_brush.Get(), fx, fy, fw, fh, 8.f, 8.f, filterFocus ? colA(kAccent, 0.85f) : col(0x323641), filterFocus ? 1.4f : 1.f);
    // sparkle / star icon
    {
        float cx = fx + 17.f, cy = fy + 16.f;
        D2D1_COLOR_F ic = filterFocus ? col(0x9DA0FF) : col(0x7C8292);
        drawLine(m_rt.Get(), m_brush.Get(), cx, cy - 5.f, cx, cy + 5.f, ic, 1.3f);
        drawLine(m_rt.Get(), m_brush.Get(), cx - 5.f, cy, cx + 5.f, cy, ic, 1.3f);
        drawLine(m_rt.Get(), m_brush.Get(), cx - 2.6f, cy - 2.6f, cx + 2.6f, cy + 2.6f, ic, 1.1f);
        drawLine(m_rt.Get(), m_brush.Get(), cx - 2.6f, cy + 2.6f, cx + 2.6f, cy - 2.6f, ic, 1.1f);
    }
    std::wstring filterText = m_filter.empty() ? L"Filter scripts..." : m_filter;
    drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, filterText, fx + 30.f, fy + 6.f, fw - 40.f, 20.f,
             m_filter.empty() ? col(0x6F7585) : col(0xE6E8EE));
    if (filterFocus && m_caretVisible) {
        float tw2 = textWidth(m_dwriteFactory.Get(), m_uiFormat, filterText);
        fillRect(m_rt.Get(), m_brush.Get(), fx + 30.f + tw2 + 1.f, fy + 7.f, 1.4f, 18.f, col(0xC7C9FF));
    }

    // section label
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, m_segMode == 0 ? L"SCRIPTS" : L"AUTOEXEC", 20.f, 136.f, 200.f, 16.f, col(0x666C7C));

    if (m_segMode == 1) {
        drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, L"No autoexec scripts", 22.f, kTreeTop + 2.f, w - 44.f, 20.f, col(0x6F7585));
        return;
    }

    std::vector<int> visible = filteredTabs(m_tabs, m_filter);
    if (visible.empty()) {
        drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, L"No matching scripts", 22.f, kTreeTop + 2.f, w - 44.f, 20.f, col(0x6F7585));
        return;
    }

    for (size_t row = 0; row < visible.size(); row++) {
        int idx = visible[row];
        float y = kTreeTop + (float)row * kTreeRowH;
        if (y > h - kTreeRowH) break;
        bool active = (idx == m_activeTab);
        if (active) {
            fillRound(m_rt.Get(), m_brush.Get(), 10.f, y, w - 20.f, 30.f, 8.f, 8.f, colA(kAccent, 0.16f));
            strokeRound(m_rt.Get(), m_brush.Get(), 10.f, y, w - 20.f, 30.f, 8.f, 8.f, colA(kAccent, 0.35f), 1.f);
        }
        D2D1_COLOR_F ic = active ? col(0xA5A7FF) : col(0x7A8090);
        D2D1_COLOR_F tc = active ? col(0xF3F4F8) : col(0xB4BAC7);
        // doc icon
        float ix = 22.f, iy = y + 8.f;
        strokeRound(m_rt.Get(), m_brush.Get(), ix, iy, 11.f, 14.f, 2.f, 2.f, ic, 1.3f);
        drawLine(m_rt.Get(), m_brush.Get(), ix + 3.f, iy + 5.f, ix + 8.f, iy + 5.f, ic, 1.1f);
        drawLine(m_rt.Get(), m_brush.Get(), ix + 3.f, iy + 8.f, ix + 8.f, iy + 8.f, ic, 1.1f);
        drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, m_tabs[idx].name, 44.f, y + 6.f, w - 80.f, 20.f, tc);
        if (active) {
            m_brush->SetColor(col(kAccent));
            m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w - 22.f, y + 15.f), 3.2f, 3.2f), m_brush.Get());
        }
    }
}

void App::drawEditor() {
    float sx = kSidebarW;
    float ew = (float)m_width - sx;
    float eh = (float)m_height - kStatusH;

    // tab strip
    fillRect(m_rt.Get(), m_brush.Get(), sx, 0, ew, kTabStripH, col(0x15171B));
    fillRect(m_rt.Get(), m_brush.Get(), sx, kTabStripH - 1, ew, 1, col(0x272A32));

    float tx = sx + 10.f;
    const float tabW = 118.f, tabH = 34.f, tabY = 6.f, gap = 4.f;
    for (size_t i = 0; i < m_tabs.size(); i++) {
        if (tx + tabW > (float)m_width - 54.f) break;
        bool active = ((int)i == m_activeTab);
        if (active) {
            fillRound(m_rt.Get(), m_brush.Get(), tx, tabY, tabW, tabH, 8.f, 8.f, col(0x22252E));
            strokeRound(m_rt.Get(), m_brush.Get(), tx, tabY, tabW, tabH, 8.f, 8.f, col(0x323642), 1.f);
            fillRound(m_rt.Get(), m_brush.Get(), tx + 12.f, tabY + tabH - 3.5f, tabW - 24.f, 2.f, 1.f, 1.f, col(kAccent));
        }
        drawText(m_rt.Get(), m_brush.Get(), m_uiFormat, m_tabs[i].name, tx + 14.f, tabY + 8.f, tabW - 24.f, 20.f,
                 active ? col(0xF0F2F6) : col(0x858C9C));
        tx += tabW + gap;
    }

    // '+' new tab
    if (tx + 30.f < (float)m_width - 54.f) {
        fillRound(m_rt.Get(), m_brush.Get(), tx + 2.f, 8.f, 30.f, 30.f, 8.f, 8.f, col(0x1E2128));
        strokeRound(m_rt.Get(), m_brush.Get(), tx + 2.f, 8.f, 30.f, 30.f, 8.f, 8.f, col(0x2E323C), 1.f);
        drawLine(m_rt.Get(), m_brush.Get(), tx + 17.f, 16.f, tx + 17.f, 30.f, col(0xA9AFBD), 1.6f);
        drawLine(m_rt.Get(), m_brush.Get(), tx + 10.f, 23.f, tx + 24.f, 23.f, col(0xA9AFBD), 1.6f);
    }

    // top-right panel toggle
    {
        float px = (float)m_width - 44.f, py = 8.f;
        bool on = m_showOutput;
        fillRound(m_rt.Get(), m_brush.Get(), px, py, 30.f, 30.f, 8.f, 8.f, on ? colA(kAccent, 0.22f) : col(0x1E2128));
        strokeRound(m_rt.Get(), m_brush.Get(), px, py, 30.f, 30.f, 8.f, 8.f, on ? colA(kAccent, 0.8f) : col(0x2E323C), 1.f);
        D2D1_COLOR_F pc = on ? col(0xB9BBFF) : col(0xA9AFBD);
        strokeRect(m_rt.Get(), m_brush.Get(), px + 8.f, py + 8.f, 14.f, 14.f, pc, 1.3f);
        fillRect(m_rt.Get(), m_brush.Get(), px + 9.3f, py + 9.3f, 4.8f, 11.4f, pc);
    }

    // editor backdrop
    fillRect(m_rt.Get(), m_brush.Get(), sx, kTabStripH, ew, eh - kTabStripH, col(0x131418));

    if (m_tabs.empty()) return;
    const std::wstring& content = m_tabs[m_activeTab].content;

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

    for (size_t i = 0; i < lines.size(); i++) {
        float y = kEditorTop + (float)i * kLineH - m_scroll;
        if (y + kLineH < kTabStripH || y > eh) continue;
        bool active = ((int)i == caretLine);
        if (active) {
            fillRect(m_rt.Get(), m_brush.Get(), sx + 1.f, y, ew - 2.f, kLineH, colA(kAccent, 0.075f));
        }
        // line number, right aligned in gutter
        std::wstring num = std::to_wstring(i + 1);
        float nw = textWidth(m_dwriteFactory.Get(), m_monoNumFormat, num);
        drawText(m_rt.Get(), m_brush.Get(), m_monoNumFormat, num, sx + kGutterW - 14.f - nw, y + 5.5f, nw + 4.f, kLineH, active ? col(0xA9AEC0) : col(0x4E5362));

        // indent guides for leading spaces
        const std::wstring& line = lines[i];
        int lead = 0;
        while (lead < (int)line.size() && line[lead] == L' ') lead++;
        for (int c = 2; c <= lead; c += 2) {
            float gx = sx + kGutterW + (float)c * kCharW + 0.5f;
            drawLine(m_rt.Get(), m_brush.Get(), gx, y, gx, y + kLineH, colA(0xFFFFFF, 0.045f), 1.f);
        }

        drawText(m_rt.Get(), m_brush.Get(), m_monoFormat, line, sx + kGutterW, y + 5.5f, ew - kGutterW - 12.f, kLineH, col(0xE2E5EC));
    }

    if (m_focus == FocusTarget::Editor && m_caretVisible) {
        float cx = sx + kGutterW + (float)caretCol * kCharW + 0.5f;
        float cy = kEditorTop + (float)caretLine * kLineH - m_scroll;
        if (cy + kLineH > kTabStripH && cy < eh) {
            fillRect(m_rt.Get(), m_brush.Get(), cx, cy + 4.f, 1.6f, kLineH - 8.f, col(0xB4B6FF));
        }
    }
}

void App::drawStatusBar() {
    float y = (float)m_height - kStatusH;
    fillRect(m_rt.Get(), m_brush.Get(), 0, y, (float)m_width, kStatusH, col(0x0F1014));
    fillRect(m_rt.Get(), m_brush.Get(), 0, y, (float)m_width, 1, col(0x242730));

    const std::wstring& content = m_tabs.empty() ? L"" : m_tabs[m_activeTab].content;
    int line = 1, colIdx = 1;
    for (int i = 0; i < m_caret && i < (int)content.size(); i++) {
        if (content[i] == L'\n') { line++; colIdx = 1; }
        else colIdx++;
    }
    int lineCount = 1;
    for (wchar_t c : content) if (c == L'\n') lineCount++;

    std::wstring name = m_tabs.empty() ? L"" : m_tabs[m_activeTab].name;

    // left: file name + Lua | + status
    float lx = 14.f;
    float fw = textWidth(m_dwriteFactory.Get(), m_smallFormat, name);
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, name, lx, y + 6.f, fw + 8.f, 18.f, col(0xD3D7E1));
    lx += fw + 8.f;
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, L"Lua |", lx, y + 6.f, 44.f, 18.f, col(0x8B91A2));
    lx += 36.f;
    // status dot
    m_brush->SetColor(m_attached ? col(0x4ADE80) : col(0xF59E0B));
    m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx + 4.f, y + 14.5f), 3.f, 3.f), m_brush.Get());
    lx += 12.f;
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, m_status, lx, y + 6.f, 220.f, 18.f,
             m_attached ? col(0x86EFAC) : col(0x9BA1B0));

    // right: cursor and document stats
    std::wstring stats = L"Ln " + std::to_wstring(line) + L", Col " + std::to_wstring(colIdx) +
                         L"  |  " + std::to_wstring(lineCount) + L" line" + (lineCount == 1 ? L"" : L"s") +
                         L"  |  " + std::to_wstring(content.size()) + L" B" +
                         L"  |  Spaces: 2  |  UTF-8  |  LF";
    float sw = textWidth(m_dwriteFactory.Get(), m_smallFormat, stats);
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, stats, (float)m_width - sw - 16.f, y + 6.f, sw + 6.f, 18.f, col(0x8B91A2));
}

void App::drawPill() {
    if (m_tabs.empty()) return;
    D2D1_RECT_F pill = pillRectFor((float)m_width, (float)m_height);
    float shadowOff = 5.f;
    fillRound(m_rt.Get(), m_brush.Get(), pill.left - 1.f, pill.top + shadowOff, kPillW + 2.f, kPillH, kPillH * 0.5f, kPillH * 0.5f, colA(0x000000, 0.38f));
    fillRound(m_rt.Get(), m_brush.Get(), pill.left, pill.top, kPillW, kPillH, kPillH * 0.5f, kPillH * 0.5f, col(0x20232A));
    strokeRound(m_rt.Get(), m_brush.Get(), pill.left, pill.top, kPillW, kPillH, kPillH * 0.5f, kPillH * 0.5f, col(0x363A45), 1.2f);

    for (int i = 0; i < 6; i++) {
        D2D1_RECT_F r = pillButtonRect(i, pill);
        float cx = (r.left + r.right) * 0.5f;
        float cy = (r.top + r.bottom) * 0.5f;
        float rad = (r.right - r.left) * 0.5f;
        bool hover = (i == m_hoverBtn);
        DWORD bg = (i == 0) ? (hover ? 0x777AF5 : kAccent) : (hover ? 0x3B404D : 0x2B2F38);
        m_brush->SetColor(col(bg));
        m_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rad, rad), m_brush.Get());
        if (i == 0) {
            if (!m_playGeo && m_d2dFactory) {
                m_d2dFactory->CreatePathGeometry(&m_playGeo);
                if (m_playGeo) {
                    ComPtr<ID2D1GeometrySink> sink;
                    m_playGeo->Open(&sink);
                    sink->BeginFigure(D2D1::Point2F(-3.5f, -5.5f), D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(D2D1::Point2F(5.5f, 0.f));
                    sink->AddLine(D2D1::Point2F(-3.5f, 5.5f));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                }
            }
            if (m_playGeo) {
                m_brush->SetColor(col(0xFFFFFF));
                m_rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy));
                m_rt->FillGeometry(m_playGeo.Get(), m_brush.Get());
                m_rt->SetTransform(D2D1::Matrix3x2F::Identity());
            }
        } else {
            D2D1_COLOR_F ic = hover ? col(0xF2F4F8) : col(0xCFD3DE);
            switch (i) {
            case 1: // trash
                drawLine(m_rt.Get(), m_brush.Get(), cx - 7.f, cy - 5.5f, cx + 7.f, cy - 5.5f, ic, 1.5f);
                fillRect(m_rt.Get(), m_brush.Get(), cx - 3.f, cy - 8.f, 6.f, 2.2f, ic);
                strokeRound(m_rt.Get(), m_brush.Get(), cx - 5.f, cy - 3.5f, 10.f, 12.f, 1.6f, 1.6f, ic, 1.5f);
                drawLine(m_rt.Get(), m_brush.Get(), cx - 2.3f, cy - 0.5f, cx - 2.3f, cy + 6.f, ic, 1.2f);
                drawLine(m_rt.Get(), m_brush.Get(), cx + 2.3f, cy - 0.5f, cx + 2.3f, cy + 6.f, ic, 1.2f);
                break;
            case 2: // copy
                strokeRound(m_rt.Get(), m_brush.Get(), cx - 7.5f, cy - 7.f, 10.f, 12.f, 2.f, 2.f, ic, 1.5f);
                fillRound(m_rt.Get(), m_brush.Get(), cx - 3.f, cy - 4.5f, 10.5f, 12.5f, 2.f, 2.f, col(bg));
                strokeRound(m_rt.Get(), m_brush.Get(), cx - 3.f, cy - 4.5f, 10.5f, 12.5f, 2.f, 2.f, ic, 1.5f);
                break;
            case 3: // terminal
                strokeRound(m_rt.Get(), m_brush.Get(), cx - 8.5f, cy - 7.f, 17.f, 14.f, 2.5f, 2.5f, ic, 1.5f);
                drawLine(m_rt.Get(), m_brush.Get(), cx - 4.5f, cy - 3.5f, cx - 1.5f, cy, ic, 1.5f);
                drawLine(m_rt.Get(), m_brush.Get(), cx - 1.5f, cy, cx - 4.5f, cy + 3.5f, ic, 1.5f);
                drawLine(m_rt.Get(), m_brush.Get(), cx + 0.5f, cy + 3.5f, cx + 5.f, cy + 3.5f, ic, 1.5f);
                break;
            case 4: // link
                m_rt->SetTransform(D2D1::Matrix3x2F::Rotation(-45.f, D2D1::Point2F(cx, cy)));
                strokeRound(m_rt.Get(), m_brush.Get(), cx - 10.f, cy - 3.6f, 10.5f, 7.2f, 3.6f, 3.6f, ic, 1.5f);
                strokeRound(m_rt.Get(), m_brush.Get(), cx - 0.5f, cy - 3.6f, 10.5f, 7.2f, 3.6f, 3.6f, ic, 1.5f);
                m_rt->SetTransform(D2D1::Matrix3x2F::Identity());
                break;
            case 5: // power
                drawPowerIcon(cx, cy, ic);
                break;
            }
        }
    }
}

void App::drawPowerIcon(float cx, float cy, D2D1_COLOR_F c) {
    if (!m_powerGeo && m_d2dFactory) {
        const float r = 8.2f;
        m_d2dFactory->CreatePathGeometry(&m_powerGeo);
        if (m_powerGeo) {
            ComPtr<ID2D1GeometrySink> sink;
            m_powerGeo->Open(&sink);
            if (sink) {
                D2D1_POINT_2F start = D2D1::Point2F(r * 0.5f, -r * 0.866f);
                D2D1_POINT_2F end = D2D1::Point2F(-r * 0.5f, -r * 0.866f);
                sink->BeginFigure(start, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(end, D2D1::SizeF(r, r), 0.f,
                                              D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
            }
        }
    }
    m_brush->SetColor(c);
    if (m_powerGeo) {
        m_rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy));
        m_rt->DrawGeometry(m_powerGeo.Get(), m_brush.Get(), 1.8f);
        m_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    drawLine(m_rt.Get(), m_brush.Get(), cx, cy - 11.5f, cx, cy - 1.5f, c, 1.8f);
}

D2D1_RECT_F App::pillButtonRect(int i, D2D1_RECT_F pill) {
    const float d = 40.f, gap = 10.f, pad = 12.f;
    float cy = (pill.top + pill.bottom) * 0.5f;
    float x = pill.left + pad + (float)i * (d + gap);
    return D2D1::RectF(x, cy - d * 0.5f, x + d, cy + d * 0.5f);
}

int App::pillButtonAt(int x, int y, D2D1_RECT_F pill) {
    for (int i = 0; i < 6; i++) {
        D2D1_RECT_F r = pillButtonRect(i, pill);
        if (x >= r.left - 2 && x <= r.right + 2 && y >= r.top - 4 && y <= r.bottom + 4) return i;
    }
    return -1;
}

void App::drawOutput() {
    float oh = 150.f;
    float sx = kSidebarW;
    float y = (float)m_height - kStatusH - oh;
    fillRect(m_rt.Get(), m_brush.Get(), sx, y, (float)m_width - sx, oh, colA(0x0B0C0F, 0.96f));
    fillRect(m_rt.Get(), m_brush.Get(), sx, y, (float)m_width - sx, 1, col(0x2C303A));
    drawText(m_rt.Get(), m_brush.Get(), m_smallFormat, L"OUTPUT", sx + 14.f, y + 8.f, 100.f, 16.f, col(0x6F7585));
    std::wstring out = m_output;
    if (out.size() > 2000) out = out.substr(out.size() - 2000);
    drawText(m_rt.Get(), m_brush.Get(), m_monoFormat, out, sx + 14.f, y + 28.f, (float)m_width - sx - 28.f, oh - 36.f, col(0xCDD2DF));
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
    float sx = kSidebarW;
    float fw = (float)m_width;
    float fh = (float)m_height;

    // top strip
    if (y < (int)kTabStripH && x > (int)sx) {
        if (x >= (int)fw - 50 && x <= (int)fw - 8) {
            m_showOutput = !m_showOutput;
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
        float tx = sx + 10.f;
        const float tabW = 118.f, gap = 4.f;
        for (size_t i = 0; i < m_tabs.size(); i++) {
            if (tx + tabW > fw - 54.f) break;
            if (x >= (int)tx && x <= (int)(tx + tabW) && y >= 6 && y <= 40) {
                m_activeTab = (int)i;
                m_caret = (int)m_tabs[i].content.size();
                m_focus = FocusTarget::Editor;
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return;
            }
            tx += tabW + gap;
        }
        if (x >= (int)(tx + 2) && x <= (int)(tx + 32) && y >= 8 && y <= 38 && tx + 30.f < fw - 54.f) {
            addTab();
            return;
        }
        return;
    }

    if (x < (int)kSidebarW) {
        // Workspace / Autoexec toggle
        if (y >= 50 && y <= 78 && x >= 16 && x <= 184) {
            m_segMode = (x < 100) ? 0 : 1;
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
        // filter box
        if (y >= 88 && y <= 122 && x >= 16 && x <= (int)kSidebarW - 16) {
            m_focus = FocusTarget::Filter;
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
        // tree list
        if (m_segMode == 0 && y >= (int)kTreeTop) {
            int row = (int)((y - kTreeTop) / kTreeRowH);
            std::vector<int> visible = filteredTabs(m_tabs, m_filter);
            if (row >= 0 && row < (int)visible.size()) {
                m_activeTab = visible[row];
                m_caret = (int)m_tabs[m_activeTab].content.size();
                m_focus = FocusTarget::Editor;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
        }
        return;
    }

    // pill hit test
    if (!m_tabs.empty()) {
        D2D1_RECT_F pill = pillRectFor(fw, fh);
        int btn = pillButtonAt(x, y, pill);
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
    if (x > (int)sx && y > (int)kTabStripH && !m_tabs.empty()) {
        m_focus = FocusTarget::Editor;
        int col = (int)((x - (sx + kGutterW)) / kCharW);
        int lineIdx = (int)((y - kEditorTop + m_scroll) / kLineH);
        std::wstring& content = m_tabs[m_activeTab].content;
        if (col < 0) col = 0;
        if (lineIdx < 0) lineIdx = 0;
        int curLine = 0, pos = 0;
        m_caret = (int)content.size();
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

void App::onMouseMove(int x, int y) {
    int hb = -1;
    if (!m_tabs.empty()) {
        D2D1_RECT_F pill = pillRectFor((float)m_width, (float)m_height);
        hb = pillButtonAt(x, y, pill);
    }
    if (hb != m_hoverBtn) {
        m_hoverBtn = hb;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void App::onMouseUp(int, int) {}

void App::onMouseWheel(int delta) {
    m_scroll -= delta / 120.f * 40.f;
    if (m_scroll < 0) m_scroll = 0;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void App::onTimer() {
    m_caretVisible = !m_caretVisible;
    if (m_hwnd) InvalidateRect(m_hwnd, nullptr, FALSE);
}
