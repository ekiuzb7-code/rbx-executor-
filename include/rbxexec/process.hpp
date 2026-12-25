#pragma once
#include <windows.h>
#include <string>

namespace rbxexec {

struct ProcessInfo {
    DWORD pid = 0;
    bool alive = false;
};

ProcessInfo findRoblox();
bool isProcessAlive(DWORD pid);
bool killRoblox();
DWORD findRobloxPid();

}
