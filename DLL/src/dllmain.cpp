// lang: C++20, file: dllmain.cpp, target: Windows 11 x64, MSVC
// desc: DLL entry — initialises JVM bridge, ticks player cache every 50ms.
//       Player cache keeps JNI calls off the D3D render thread to prevent
//       deadlocks when Minecraft's inventory/craft UI is open.

#define NOMINMAX
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS

#include "../include/jvm_bridge.hpp"

#include <thread>
#include <chrono>
#include <atomic>

static std::atomic<bool> g_panic{ false };

static void main_thread()
{
    using namespace std::chrono_literals;

    // Wait for JVM to be ready (Minecraft may not have loaded jvm.dll yet).
    while (!g_panic)
    {
        if (waze::jvm::init()) break;
        std::this_thread::sleep_for(500ms);
    }

    // Tick player cache at ~20Hz. All JNI reads live here — the render thread
    // (h_Present) reads only the cached snapshot, never touches JNI directly.
    while (!g_panic)
    {
        waze::jvm::tick_cache();
        std::this_thread::sleep_for(50ms);
    }

    waze::jvm::detach();
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hInst);
        std::thread(main_thread).detach();
    }
    if (reason == DLL_PROCESS_DETACH)
        g_panic = true;

    return TRUE;
}
