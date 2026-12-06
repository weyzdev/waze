// lang: C++20, file: dllmain.cpp, target: Windows 11 x64, MSVC
// desc: DLL entry — initialises JVM bridge, ticks player cache every 50ms.
//       Player cache keeps JNI calls off the D3D render thread to prevent
//       deadlocks when Minecraft's inventory/craft UI is open.
//
// NOTE: std::thread is NOT used in DllMain — loader lock makes it unsafe
//       under manual-map injection. CreateThread is used instead.

// config.hpp must come first — it defines NOMINMAX before windows.h.
// WIN32_NO_STATUS must NOT be defined here: anti_debug.hpp no longer
// includes ntstatus.h (which caused 64 C4005 redefinitions and broke
// the waze::cfg namespace parse). See anti_debug.hpp for details.
#include "../include/config.hpp"
#include "../include/jvm_bridge.hpp"
#include "../include/anti_debug.hpp"
#include "../include/peb_hide.hpp"
#include "../include/dx_hook.hpp"

#include <chrono>

static DWORD WINAPI main_thread(LPVOID)
{
    // Anti-debug gate — silent exit if analyst environment detected
    if (waze::evasion::debugger_present())
        return 0;

    // Wait for JVM (Minecraft loads jvm.dll after process init)
    while (!cfg::g_panic)
    {
        if (waze::jvm::init()) break;
        Sleep(500);
    }

    // Hook D3D Present via CreateSwapChain intercept
    waze::dx::hook_present();

    // Hide from PEB module list (after all imports resolved)
    waze::evasion::hide_from_peb();

    // Main loop — tick player cache at ~20Hz.
    // All JNI reads live here; render thread reads only the cached snapshot.
    while (!cfg::g_panic)
    {
        waze::jvm::tick_cache();
        Sleep(50);
    }

    // Cleanup
    waze::dx::unhook_present();
    waze::jvm::detach();
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hInst);
        // CreateThread is loader-lock safe (unlike std::thread under manual map)
        HANDLE h = CreateThread(nullptr, 0, main_thread, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    }
    if (reason == DLL_PROCESS_DETACH)
        cfg::g_panic = true;

    return TRUE;
}
