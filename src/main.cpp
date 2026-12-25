#include <windows.h>
#include <memory>
#include "ui/app.hpp"
#include "rbxexec/sandbox.hpp"

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    (void)hr;
    int code = 0;
    {
        auto app = std::make_unique<rbxexec::App>();
        if (app->init(hInst)) {
            code = app->run();
        }
    }
    CoUninitialize();
    return code;
}
