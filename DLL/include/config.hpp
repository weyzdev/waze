// lang: C++17, file: config.hpp, target: Windows 11 x64, MSVC
// desc: Global feature toggles, sliders, RNG state shared across modules

#pragma once
#ifndef NOMINMAX
#  define NOMINMAX  // prevent windows.h from defining min/max macros
#endif
#include <windows.h>
#include <atomic>
#include <random>
#include <mutex>

namespace cfg
{
    // ── Global ────────────────────────────────────────────────────────────
    inline std::atomic<bool> g_panic      { false };
    inline std::atomic<bool> g_hud_open   { false };
    inline std::mutex        g_cfg_mtx;

    // ── RNG (seeded per-session, not per-call) ────────────────────────────
    inline std::mt19937 g_rng { std::random_device{}() };

    inline int rand_int(int lo, int hi)
    {
        std::uniform_int_distribution<int> d(lo, hi);
        return d(g_rng);
    }
    inline float rand_float(float lo, float hi)
    {
        std::uniform_real_distribution<float> d(lo, hi);
        return d(g_rng);
    }
    // Gaussian jitter (Box-Muller) for click timing
    inline double gauss(double mean, double stddev)
    {
        std::normal_distribution<double> d(mean, stddev);
        return d(g_rng);
    }

    // ── KillAura ──────────────────────────────────────────────────────────
    struct KillAura {
        bool  enabled       = false;
        float range         = 3.2f;      // blocks
        int   cps           = 12;
        int   cps_jitter_ms = 4;         // ±ms
        int   target_prio   = 0;         // 0=Nearest 1=LowestHP 2=LookingAt
        bool  attack_invis  = false;
        bool  swing_anim    = true;
        bool  silent_rot    = true;
        float smooth_speed  = 8.f;       // deg/tick
    } killaura;

    // ── TPAura ────────────────────────────────────────────────────────────
    struct TPAura {
        bool  enabled        = false;
        int   max_targets    = 2;
        int   burst_delay_ms = 2;
        int   min_ping_ms    = 60;
        bool  auto_trigger   = false;
    } tpaura;

    // ── Speed ─────────────────────────────────────────────────────────────
    struct Speed {
        bool  enabled         = false;
        int   mode            = 0;       // 0=BHop 1=Speed 2=Strafe
        float multiplier      = 1.2f;
        int   bhop_jitter_tck = 1;
    } speed;

    // ── Fly ───────────────────────────────────────────────────────────────
    struct Fly {
        bool  enabled       = false;
        int   mode          = 0;         // 0=Glide 1=Bounce 2=Creative
        float glide_drop    = 0.03f;     // blocks/tick descent
        float fly_speed     = 1.0f;
    } fly;

    // ── PlayerESP ─────────────────────────────────────────────────────────
    struct ESP {
        bool  enabled       = false;
        int   box_style     = 0;         // 0=2D 1=3D 2=skeleton 3=corner
        float max_dist      = 60.f;
        bool  show_health   = true;
        bool  show_dist     = true;
        bool  no_friendly   = true;
        float alpha         = 0.65f;
    } esp;

    // ── Nametags ──────────────────────────────────────────────────────────
    struct Nametags {
        bool  enabled        = false;
        float render_dist    = 100.f;
        bool  through_walls  = true;
        bool  show_hp        = true;
        bool  show_item      = true;
        float font_scale     = 1.f;
        bool  bg_box         = true;
    } nametags;

    // ── AutoClicker ───────────────────────────────────────────────────────
    struct AutoClicker {
        bool  enabled        = false;
        int   lmb_cps        = 12;
        int   rmb_cps        = 8;
        int   jitter_ms      = 4;
        bool  micro_move     = true;
        int   micro_px       = 2;
        bool  only_on_hold   = true;
    } autoclicker;

    // ── Left Click Macro ──────────────────────────────────────────────────
    struct LCMacro {
        bool  enabled        = false;
        int   synth_per_click = 2;
        int   burst_window_ms = 60;
        bool  only_in_range  = true;
    } lcmacro;

    // ── Scaffold ──────────────────────────────────────────────────────────
    struct Scaffold {
        bool  enabled       = false;
        int   mode          = 0;         // 0=Silent 1=Smooth 2=Godbridge
        float rot_speed     = 25.f;      // deg/tick (smooth mode)
        int   place_delay   = 1;         // ticks
        bool  only_sneaking = false;
    } scaffold;

    // ── Discord RPC ───────────────────────────────────────────────────────
    struct DiscordRPC {
        bool  enabled       = false;
        bool  show_features = true;
        char  status[33]    = "Waze v1.0";
        char  app_id[64]    = "YOUR_APP_ID";
    } discord;
}
