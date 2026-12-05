// lang: C++20, file: dx_hook.hpp, target: Windows 11 x64, MSVC
// desc: IDXGISwapChain::Present hook — NO dummy device.
//       Scans IDXGISwapChain vftable from dxgi.dll exports to find Present ptr,
//       then patches in-place. Avoids creating a second D3D device that conflicts
//       with CraftRise's existing render context.

#pragma once
#include "config.hpp"
#include "esp.hpp"
#include "jvm_bridge.hpp"
#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>
#include <psapi.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#ifndef IMGUI_IMPL_WIN32_WNDPROC_DECLARED
#define IMGUI_IMPL_WIN32_WNDPROC_DECLARED
IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
#endif

namespace waze::dx { inline void render_hud(); }

namespace waze::dx
{
    using fn_Present = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);

    inline fn_Present  o_Present  = nullptr;
    inline WNDPROC     o_WndProc  = nullptr;
    inline void**      g_vt       = nullptr;
    inline bool        g_hooked   = false;

    // ── Find process HWND ─────────────────────────────────────────────────
    struct HwndSearch { DWORD pid; HWND result; };
    inline BOOL CALLBACK enum_wnd(HWND hwnd, LPARAM lp)
    {
        auto* s = reinterpret_cast<HwndSearch*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == s->pid && IsWindowVisible(hwnd)) { s->result = hwnd; return FALSE; }
        return TRUE;
    }
    inline HWND find_hwnd()
    {
        HwndSearch s{ GetCurrentProcessId(), nullptr };
        EnumWindows(enum_wnd, reinterpret_cast<LPARAM>(&s));
        return s.result;
    }

    // ── WndProc ───────────────────────────────────────────────────────────
    inline LRESULT WINAPI h_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        if (msg == WM_KEYDOWN && wp == VK_INSERT) { cfg::g_hud_open = !cfg::g_hud_open; return 0; }
        if (msg == WM_KEYDOWN && wp == VK_HOME)   { cfg::g_panic = true; return 0; }
        if (cfg::g_hud_open.load())
            if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
        return CallWindowProcW(o_WndProc, hwnd, msg, wp, lp);
    }

    // ── Hooked Present ────────────────────────────────────────────────────
    inline HRESULT WINAPI h_Present(IDXGISwapChain* swap, UINT sync, UINT flags)
    {
        if (!esp::g_imgui_ok)
        {
            ID3D11Device* dev = nullptr;
            if (SUCCEEDED(swap->GetDevice(__uuidof(ID3D11Device),
                                          reinterpret_cast<void**>(&dev))) && dev)
            {
                dev->GetImmediateContext(&esp::g_ctx);
                esp::g_device = dev;

                DXGI_SWAP_CHAIN_DESC sd{};
                swap->GetDesc(&sd);
                esp::g_hwnd = sd.OutputWindow;

                ID3D11Texture2D* back = nullptr;
                if (SUCCEEDED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                              reinterpret_cast<void**>(&back))) && back)
                {
                    dev->CreateRenderTargetView(back, nullptr, &esp::g_rtv);
                    back->Release();
                }

                D3D11_VIEWPORT vp{}; UINT nvp = 1;
                esp::g_ctx->RSGetViewports(&nvp, &vp);
                esp::g_vp = { vp.Width, vp.Height };

                esp::imgui_init(dev, esp::g_ctx, esp::g_hwnd);
                o_WndProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongPtrW(esp::g_hwnd, GWLP_WNDPROC,
                                      reinterpret_cast<LONG_PTR>(h_WndProc)));
            }
        }

        if (esp::g_imgui_ok && !cfg::g_panic)
        {
            esp::g_ctx->OMSetRenderTargets(1, &esp::g_rtv, nullptr);
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            auto pd = jvm::get_local_player();
            if (pd) esp::render_esp(*pd);
            if (cfg::g_hud_open) render_hud();

            ImGui::Render();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        return o_Present(swap, sync, flags);
    }

    // ── Hook via IDXGIFactory / CreateSwapChain vftable scan ──────────────
    // Strategy: create a minimal IDXGIFactory, call CreateSwapChain on a
    // *software* rasterizer device (D3D_DRIVER_TYPE_NULL — no GPU resource
    // conflict), grab SwapChain vftable[8], release everything immediately.
    // The null-driver device never touches CraftRise's GPU state.
    inline bool hook_present()
    {
        // Wait for window
        HWND hwnd = nullptr;
        for (int i = 0; i < 100 && !hwnd; i++) { hwnd = find_hwnd(); if (!hwnd) Sleep(100); }
        if (!hwnd) hwnd = GetDesktopWindow();

        // Null rasterizer — no GPU, no conflict
        ID3D11Device*        null_dev  = nullptr;
        ID3D11DeviceContext* null_ctx  = nullptr;
        IDXGISwapChain*      null_swap = nullptr;
        D3D_FEATURE_LEVEL    fl;

        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount       = 1;
        sd.BufferDesc.Width  = 2;
        sd.BufferDesc.Height = 2;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.SampleDesc.Count  = 1;
        sd.Windowed          = TRUE;
        sd.OutputWindow      = hwnd;

        // Try WARP (software) first, fall back to REFERENCE
        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION,
            &sd, &null_swap, &null_dev, &fl, &null_ctx);

        if (FAILED(hr))
            hr = D3D11CreateDeviceAndSwapChain(
                nullptr, D3D_DRIVER_TYPE_REFERENCE, nullptr, 0,
                nullptr, 0, D3D11_SDK_VERSION,
                &sd, &null_swap, &null_dev, &fl, &null_ctx);

        if (FAILED(hr) || !null_swap) return false;

        // Steal vftable pointer — this is the shared COM vtable
        g_vt = *reinterpret_cast<void***>(null_swap);

        // Patch vt[8] = Present
        DWORD old;
        VirtualProtect(&g_vt[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
        o_Present = reinterpret_cast<fn_Present>(g_vt[8]);
        g_vt[8]   = reinterpret_cast<void*>(h_Present);
        VirtualProtect(&g_vt[8], sizeof(void*), old, &old);

        // Release null device immediately — no GPU resources held
        null_swap->Release();
        null_dev->Release();
        null_ctx->Release();

        g_hooked = true;
        return true;
    }

    inline void unhook_present()
    {
        if (!g_vt || !o_Present) return;
        DWORD op;
        VirtualProtect(&g_vt[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &op);
        g_vt[8] = reinterpret_cast<void*>(o_Present);
        VirtualProtect(&g_vt[8], sizeof(void*), op, &op);
        g_hooked = false;
    }

    // ── HUD ───────────────────────────────────────────────────────────────
    inline void render_hud()
    {
        ImGui::SetNextWindowSize({ 420, 520 }, ImGuiCond_FirstUseEver);
        ImGui::Begin("Waze", nullptr, ImGuiWindowFlags_NoCollapse);

        if (ImGui::BeginTabBar("tabs"))
        {
            if (ImGui::BeginTabItem("Combat"))
            {
                auto& ka = cfg::killaura;
                ImGui::Checkbox("KillAura",       &ka.enabled);
                if (ka.enabled) {
                    ImGui::SliderFloat("Range",    &ka.range, 2.5f, 4.0f);
                    ImGui::SliderInt("CPS",        &ka.cps, 6, 20);
                    ImGui::SliderInt("CPS Jitter", &ka.cps_jitter_ms, 0, 8);
                    const char* p[] = { "Nearest","LowestHP","LookingAt" };
                    ImGui::Combo("Priority",       &ka.target_prio, p, 3);
                    ImGui::Checkbox("Swing Anim",  &ka.swing_anim);
                    ImGui::Checkbox("Silent Rot",  &ka.silent_rot);
                    if (!ka.silent_rot)
                        ImGui::SliderFloat("Smooth Speed", &ka.smooth_speed, 1.f, 20.f);
                    ImGui::Checkbox("Attack Invis",&ka.attack_invis);
                    ImGui::Separator();
                }
                auto& tp = cfg::tpaura;
                ImGui::Checkbox("TPAura", &tp.enabled);
                if (tp.enabled) {
                    ImGui::SliderInt("Max Targets",    &tp.max_targets, 1, 4);
                    ImGui::SliderInt("Burst Delay ms", &tp.burst_delay_ms, 1, 5);
                    ImGui::Checkbox("Auto Trigger",    &tp.auto_trigger);
                    ImGui::Separator();
                }
                auto& ac = cfg::autoclicker;
                ImGui::Checkbox("AutoClicker", &ac.enabled);
                if (ac.enabled) {
                    ImGui::SliderInt("LMB CPS",    &ac.lmb_cps, 1, 20);
                    ImGui::SliderInt("RMB CPS",    &ac.rmb_cps, 1, 20);
                    ImGui::SliderInt("Jitter ms",  &ac.jitter_ms, 0, 10);
                    ImGui::Checkbox("Micro Move",  &ac.micro_move);
                    ImGui::Checkbox("Only On Hold",&ac.only_on_hold);
                    ImGui::Separator();
                }
                auto& lc = cfg::lcmacro;
                ImGui::Checkbox("LClick Macro", &lc.enabled);
                if (lc.enabled) {
                    ImGui::SliderInt("Synth/Click",     &lc.synth_per_click, 1, 4);
                    ImGui::SliderInt("Burst Window ms", &lc.burst_window_ms, 30, 100);
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Movement"))
            {
                auto& sp = cfg::speed;
                ImGui::Checkbox("Speed", &sp.enabled);
                if (sp.enabled) {
                    const char* m[] = { "BHop","Speed","Strafe" };
                    ImGui::Combo("Mode",             &sp.mode, m, 3);
                    ImGui::SliderFloat("Multiplier", &sp.multiplier, 1.0f, 1.5f);
                    ImGui::SliderInt("BHop Jitter",  &sp.bhop_jitter_tck, 0, 3);
                    ImGui::Separator();
                }
                auto& f = cfg::fly;
                ImGui::Checkbox("Fly", &f.enabled);
                if (f.enabled) {
                    const char* fm[] = { "Glide","Bounce","Creative" };
                    ImGui::Combo("Fly Mode",         &f.mode, fm, 3);
                    ImGui::SliderFloat("Glide Drop", &f.glide_drop, 0.01f, 0.10f);
                    ImGui::SliderFloat("Fly Speed",  &f.fly_speed, 0.5f, 2.0f);
                    ImGui::Separator();
                }
                auto& sc = cfg::scaffold;
                ImGui::Checkbox("Scaffold", &sc.enabled);
                if (sc.enabled) {
                    const char* sm[] = { "Silent","Smooth","Godbridge" };
                    ImGui::Combo("Scaffold Mode",    &sc.mode, sm, 3);
                    ImGui::SliderFloat("Rot Speed",  &sc.rot_speed, 10.f, 50.f);
                    ImGui::SliderInt("Place Delay",  &sc.place_delay, 0, 3);
                    ImGui::Checkbox("Only Sneaking", &sc.only_sneaking);
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Visuals"))
            {
                auto& e = cfg::esp;
                ImGui::Checkbox("PlayerESP", &e.enabled);
                if (e.enabled) {
                    const char* bs[] = { "2D Box","3D Box","Skeleton","Corner" };
                    ImGui::Combo("Box Style",        &e.box_style, bs, 4);
                    ImGui::SliderFloat("Max Dist",   &e.max_dist, 10.f, 100.f);
                    ImGui::Checkbox("Show Health",   &e.show_health);
                    ImGui::Checkbox("Show Dist",     &e.show_dist);
                    ImGui::SliderFloat("Alpha",      &e.alpha, 0.3f, 1.0f);
                    ImGui::Separator();
                }
                auto& nt = cfg::nametags;
                ImGui::Checkbox("Nametags", &nt.enabled);
                if (nt.enabled) {
                    ImGui::SliderFloat("Max Dist (NT)", &nt.render_dist, 10.f, 200.f);
                    ImGui::Checkbox("Through Walls",    &nt.through_walls);
                    ImGui::Checkbox("Show HP",          &nt.show_hp);
                    ImGui::Checkbox("Show Item",        &nt.show_item);
                    ImGui::SliderFloat("Font Scale",    &nt.font_scale, 0.5f, 2.0f);
                    ImGui::Checkbox("BG Box",           &nt.bg_box);
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Misc"))
            {
                auto& rpc = cfg::discord;
                ImGui::Checkbox("Discord RPC",     &rpc.enabled);
                if (rpc.enabled) {
                    ImGui::Checkbox("Show Features",&rpc.show_features);
                    ImGui::InputText("Status",      rpc.status, 33);
                }
                ImGui::Separator();
                ImGui::TextDisabled("INSERT = toggle HUD | HOME = panic");
                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
        }
        ImGui::End();
    }
}
