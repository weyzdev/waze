// lang: C++17, file: autoclicker.hpp, target: Windows 11 x64, MSVC
// desc: AutoClicker (continuous LMB/RMB) + Left-Click Macro (burst on physical click)
//       Gaussian jitter, micro-movement, GetAsyncKeyState gate, SendInput path.

#pragma once
#include "config.hpp"
#include <windows.h>
#include <chrono>
#include <cmath>
#include <thread>

namespace waze::features
{
    using clk = std::chrono::steady_clock;
    using ms  = std::chrono::milliseconds;
    using us  = std::chrono::microseconds;

    // ── Micro-movement helper ─────────────────────────────────────────────
    // Injects ±N pixel random mouse delta before each synthetic click.
    // Mimics finger instability — defeats "cursor stationary during burst" check.
    static void micro_move(int max_px)
    {
        int dx = cfg::rand_int(-max_px, max_px);
        int dy = cfg::rand_int(-max_px, max_px);
        if (dx == 0 && dy == 0) return;
        INPUT in{};
        in.type       = INPUT_MOUSE;
        in.mi.dwFlags = MOUSEEVENTF_MOVE;
        in.mi.dx      = dx;
        in.mi.dy      = dy;
        SendInput(1, &in, sizeof(INPUT));
    }

    // ── Single click via SendInput ────────────────────────────────────────
    static void send_click(DWORD down_flag, DWORD up_flag)
    {
        INPUT in[2]{};
        in[0].type       = INPUT_MOUSE;
        in[0].mi.dwFlags = down_flag;
        in[1].type       = INPUT_MOUSE;
        in[1].mi.dwFlags = up_flag;
        SendInput(2, in, sizeof(INPUT));
    }

    static void lmb_click() { send_click(MOUSEEVENTF_LEFTDOWN,  MOUSEEVENTF_LEFTUP);  }
    static void rmb_click() { send_click(MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP); }

    // ── AutoClicker ───────────────────────────────────────────────────────
    struct AutoClicker
    {
        clk::time_point last_lmb, last_rmb;
        bool prev_lmb = false;

        // Returns jittered interval in microseconds from CPS setting
        int64_t interval_us(int cps, int jitter_ms)
        {
            double base_us = 1'000'000.0 / static_cast<double>(cps);
            // Gaussian jitter (stddev = jitter_ms * 1000 / 2 µs)
            double j = cfg::gauss(0.0, static_cast<double>(jitter_ms) * 500.0);
            return static_cast<int64_t>((std::max)(10'000.0, base_us + j));
        }

        // Call from dedicated thread loop — spins at ~1kHz
        void tick()
        {
            if (cfg::g_panic) return;

            auto& ac = cfg::autoclicker;
            if (!ac.enabled) return;

            auto now = clk::now();

            // ── Left mouse button ─────────────────────────────────────────
            {
                bool phys_held = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
                // Gate: only fire when physically holding LMB
                if (!ac.only_on_hold || phys_held)
                {
                    int64_t diff = std::chrono::duration_cast<us>(now - last_lmb).count();
                    if (diff >= interval_us(ac.lmb_cps, ac.jitter_ms))
                    {
                        if (ac.micro_move)
                            micro_move(ac.micro_px);
                        lmb_click();
                        last_lmb = now;
                    }
                }
            }

            // ── Right mouse button ────────────────────────────────────────
            {
                bool phys_held = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
                if (!ac.only_on_hold || phys_held)
                {
                    int64_t diff = std::chrono::duration_cast<us>(now - last_rmb).count();
                    if (diff >= interval_us(ac.rmb_cps, ac.jitter_ms))
                    {
                        if (ac.micro_move)
                            micro_move(ac.micro_px);
                        rmb_click();
                        last_rmb = now;
                    }
                }
            }
        }
    };

    // ── Left-Click Macro ──────────────────────────────────────────────────
    // On each rising edge of LMB, fire N synthetic clicks inside a burst window.
    // Distribute clicks with Gaussian spacing within the window.
    struct LCMacro
    {
        bool prev_lmb = false;

        void tick()
        {
            if (cfg::g_panic) return;
            auto& lc = cfg::lcmacro;
            if (!lc.enabled) return;

            bool cur_lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
            bool rising  = cur_lmb && !prev_lmb;
            prev_lmb     = cur_lmb;
            if (!rising) return;

            int   n   = lc.synth_per_click;
            int   win = lc.burst_window_ms;

            // Fire N synthetic clicks distributed across window ms
            // Run in background thread so caller returns immediately
            std::thread([n, win]() {
                int intervals = n + 1;
                for (int i = 0; i < n; i++)
                {
                    // Gaussian position within [0, window]
                    double mean    = static_cast<double>(win) * (i + 1) / intervals;
                    double stddev  = static_cast<double>(win) / (intervals * 3.0);
                    double delay_ms = std::clamp(cfg::gauss(mean, stddev),
                                                 0.0, static_cast<double>(win));
                    std::this_thread::sleep_for(us(static_cast<int64_t>(delay_ms * 1000)));
                    lmb_click();
                }
            }).detach();
        }
    };

    inline AutoClicker g_autoclicker;
    inline LCMacro     g_lcmacro;
}
