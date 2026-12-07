// lang: C++20, file: dllmain.cpp, target: Windows 11 x64, MSVC
// desc: DLL entry — JVM bridge, D3D hook, feature worker threads.
//       Player cache keeps JNI off the D3D render thread to prevent
//       deadlocks when Minecraft's inventory/craft UI is open.
//
// Thread layout:
//   main_thread   — JVM init, D3D hook, 50ms feature loop (JNI-safe)
//   clicker_thread — AutoClicker+LCMacro at ~1kHz (SendInput only, no JNI)
//
// NOTE: CreateThread is used throughout — std::thread in DllMain is unsafe
//       under manual-map injection due to loader lock.

// config.hpp must come first — it defines NOMINMAX before windows.h.
// WIN32_NO_STATUS must NOT be defined here: anti_debug.hpp no longer
// includes ntstatus.h (which caused 64 C4005 redefinitions and broke
// the cfg namespace parse). See anti_debug.hpp for details.
#include "../include/config.hpp"
#include "../include/jvm_bridge.hpp"
#include "../include/anti_debug.hpp"
#include "../include/peb_hide.hpp"
#include "../include/dx_hook.hpp"
#include "../include/killaura.hpp"
#include "../include/movement.hpp"
#include "../include/scaffold.hpp"
#include "../include/autoclicker.hpp"

#include <chrono>

// ── AutoClicker thread — spins at ~1kHz, SendInput only, no JNI ──────────
// Runs independently of the 50ms JNI worker so click timing is not
// subject to JVM GC pauses or JNI lock contention.
static DWORD WINAPI clicker_thread(LPVOID)
{
    while (!cfg::g_panic)
    {
        waze::features::g_autoclicker.tick();
        waze::features::g_lcmacro.tick();
        Sleep(1);   // ~1kHz ceiling; actual fire rate controlled by CPS interval
    }
    return 0;
}

// ── Main feature worker — 50ms JNI tick loop ─────────────────────────────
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

    // Hook D3D Present via CreateSwapChain intercept.
    // Retry until the hook installs — CraftRise may not have called
    // CreateDXGIFactory yet right after JVM attaches.
    // hook_present() returns false if CreateDXGIFactory fails (too early);
    // in that case sleep and retry. Give up after 60 s (120 × 500 ms).
    for (int attempt = 0; attempt < 120 && !cfg::g_panic; ++attempt)
    {
        if (waze::dx::hook_present()) break;
        Sleep(500);
    }

    // Hide from PEB module list (after all imports resolved)
    waze::evasion::hide_from_peb();

    // Start dedicated AutoClicker thread (1kHz, no JNI)
    HANDLE hClicker = CreateThread(nullptr, 0, clicker_thread, nullptr, 0, nullptr);
    if (hClicker) CloseHandle(hClicker);

    // Main loop — 50ms tick.
    // tick_cache() first so all features see fresh player data this tick.
    // Feature ticks use get_local_player() (direct JNI) for mutable fields
    // (motionX/Y/Z writes); read-only display paths use get_cached_player().
    while (!cfg::g_panic)
    {
        waze::jvm::tick_cache();

        waze::features::g_killaura.tick();
        waze::features::g_speed.tick();
        waze::features::g_fly.tick();
        waze::features::g_tpaura.tick();
        waze::features::g_scaffold.tick();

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
