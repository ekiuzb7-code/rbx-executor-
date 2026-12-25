#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <memory>

namespace rbxexec {

struct ScriptTab {
    std::wstring name;
    std::wstring content;
};

enum class FocusTarget { None, Filter, Editor };

class App {
public:
    bool init(HINSTANCE hInst);
    int run();

    void onPaint();
    void onResize(UINT w, UINT h);
    void onChar(wchar_t ch);
    void onKeyDown(UINT vk);
    void onMouseDown(int x, int y);
    void onMouseMove(int x, int y);
    void onMouseUp(int x, int y);
    void onMouseWheel(int delta);
    void onTimer();

    void runActiveScript();
    void attachRoblox();
    void killRoblox();
    void openFile();
    void saveFile();
    void copyScript();
    void deleteScript();
    void addTab();
    void setStatus(const std::wstring& s);

private:
    void createDeviceResources();
    void releaseDeviceResources();
    void drawUI();
    void drawSidebar();
    void drawEditor();
    void drawStatusBar();
    void drawPill();
    void drawOutput();
    D2D1_RECT_F pillButtonRect(int i, D2D1_RECT_F pill);
    int pillButtonAt(int x, int y, D2D1_RECT_F pill);
    void drawPowerIcon(float cx, float cy, D2D1_COLOR_F c);

    HINSTANCE m_hInst = nullptr;
    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    UINT m_width = 0;
    UINT m_height = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> m_d2dFactory;
    Microsoft::WRL::ComPtr<IDWriteFactory> m_dwriteFactory;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> m_rt;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> m_brush;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> m_playGeo;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> m_powerGeo;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_uiFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_monoFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_monoNumFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_smallFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_titleFormat;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> m_iconFormat;

    std::vector<ScriptTab> m_tabs;
    int m_activeTab = 0;
    int m_segMode = 0;
    int m_hoverBtn = -1;
    int m_caret = 0;
    bool m_caretVisible = true;
    FocusTarget m_focus = FocusTarget::Editor;
    std::wstring m_filter;
    std::wstring m_status = L"Not attached";
    std::wstring m_output;
    bool m_showOutput = false;
    bool m_attached = false;
    DWORD m_attachedPid = 0;
    float m_scroll = 0.f;
    std::unique_ptr<class Sandbox> m_sandbox;
};

}
