// lang: C++20, file: dllmain.cpp, target: Windows 11 x64, MSVC
// desc: waze.dll entry — anti-debug, PEB hide, JVM attach, hook Present, tick loop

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
#include "../include/dx_hook.hpp"

#include <thread>
#include <chrono>

using namespace waze;

// ── Tick thread ───────────────────────────────────────────────────────────
static void tick_loop()
{
    using namespace std::chrono;
    using namespace std::this_thread;

    // Give CraftRise time to fully initialize before we start hooking
    sleep_for(milliseconds(2000));

    // Hook IDXGIFactory::CreateSwapChain — patches in-place, no dummy device
    // CraftRise will call CreateSwapChain during renderer init and we intercept it
    dx::hook_present();

    // Wait for JVM (up to 15 seconds)
    int jvm_wait = 0;
    while (!jvm::init() && jvm_wait++ < 150)
        sleep_for(milliseconds(100));

    while (true)
    {
        if (cfg::g_panic)
        {
            dx::unhook_present();
            jvm::detach();
            return;
        }

        auto tick_start = steady_clock::now();

        features::g_killaura.tick();
        features::g_scaffold.tick();
        features::g_speed.tick();
        features::g_fly.tick();
        features::g_tpaura.tick();

        auto elapsed = duration_cast<milliseconds>(steady_clock::now() - tick_start);
        auto remain  = milliseconds(50) - elapsed;
        if (remain.count() > 0)
            sleep_for(remain);
    }
}

// ── AutoClicker thread ────────────────────────────────────────────────────
static void autoclicker_loop()
{
    using namespace std::chrono;
    using namespace std::this_thread;

    sleep_for(milliseconds(2500)); // wait for init

    while (!cfg::g_panic)
    {
        features::g_autoclicker.tick();
        features::g_lcmacro.tick();
        sleep_for(microseconds(1000));
    }
}

// ── DllMain ───────────────────────────────────────────────────────────────
BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hInst);

        if (evasion::debugger_present())
            return TRUE;

        evasion::hide_from_peb();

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
