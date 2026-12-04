// lang: C++20, file: dllmain.cpp, target: Windows 11 x64, MSVC
// desc: waze.dll entry — anti-debug, PEB hide, JVM attach, hook Present, run tick loop

#define NOMINMAX
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>

#include "../include/anti_debug.hpp"
#include "../include/peb_hide.hpp"
#include "../include/config.hpp"
#include "../include/jvm_bridge.hpp"
#include "../include/rotation.hpp"
#include "../include/killaura.hpp"
#include "../include/autoclicker.hpp"
#include "../include/scaffold.hpp"
#include "../include/movement.hpp"
#include "../include/dx_hook.hpp"  // includes esp.hpp internally

#include <thread>
#include <chrono>

using namespace waze;

// ── Tick thread ───────────────────────────────────────────────────────────
// Runs all game-logic modules at ~20 ticks/sec (50ms) matching Minecraft's
// server tick rate. AutoClicker runs at higher rate in its own thread.
static void tick_loop()
{
    using namespace std::chrono;
    using namespace std::this_thread;

    // Wait for JVM to be ready (up to 10 seconds)
    int jvm_wait = 0;
    while (!jvm::init() && jvm_wait++ < 100)
        sleep_for(milliseconds(100));

    // Hook DirectX Present for HUD + ESP
    if (!dx::hook_present()) {
        // DX hook failed — ESP/HUD won't render, combat features still work
    }

    while (true)
    {
        // Panic: disable everything, restore hooks, exit thread
        if (cfg::g_panic)
        {
            dx::unhook_present();
            jvm::detach();
            return;
        }

        auto tick_start = steady_clock::now();

        // ── Feature ticks ─────────────────────────────────────────────
        features::g_killaura.tick();
        features::g_scaffold.tick();
        features::g_speed.tick();
        features::g_fly.tick();
        features::g_tpaura.tick();

        // LCMacro ticks at 1kHz in autoclicker thread — not here
        // TPAura has its own burst timing internally

        // ── Drift to 50ms (20 TPS) ────────────────────────────────────
        auto elapsed = duration_cast<milliseconds>(steady_clock::now() - tick_start);
        auto remain  = milliseconds(50) - elapsed;
        if (remain.count() > 0)
            sleep_for(remain);
    }
}

// ── AutoClicker thread ────────────────────────────────────────────────────
// Runs at ~1kHz — finer click timing than game tick allows.
static void autoclicker_loop()
{
    using namespace std::chrono;
    using namespace std::this_thread;

    while (!cfg::g_panic)
    {
        features::g_autoclicker.tick();
        features::g_lcmacro.tick();
        sleep_for(microseconds(1000));  // 1ms
    }
}

// ── DllMain ───────────────────────────────────────────────────────────────
BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hInst);

        // 1. Anti-debug — silent exit if analysis env detected
        if (evasion::debugger_present())
            return TRUE;  // load succeeds but nothing runs

        // 2. Hide ourselves from PEB Ldr module list
        //    (call after all imports are resolved — DllMain is safe here)
        evasion::hide_from_peb();

        // 3. Spin up threads
        std::thread(tick_loop).detach();
        std::thread(autoclicker_loop).detach();
    }

    if (reason == DLL_PROCESS_DETACH)
    {
        cfg::g_panic = true;
        dx::unhook_present();
        jvm::detach();
    }

    return TRUE;
}
