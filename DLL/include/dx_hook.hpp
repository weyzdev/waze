// lang: C++20, file: dx_hook.hpp, target: Windows 11 x64, MSVC
// desc: IDXGISwapChain::Present mid-function detour + WndProc subclass
//       HUD rendered via ImGui — INSERT to toggle, HOME = panic

#pragma once
#include "config.hpp"
#include "esp.hpp"
#include "jvm_bridge.hpp"
#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

// Explicit forward declare in case imgui_impl_win32.h was already processed
// before dx_hook.hpp — ensures the symbol is visible at this call site
#ifndef IMGUI_IMPL_WIN32_WNDPROC_DECLARED
#define IMGUI_IMPL_WIN32_WNDPROC_DECLARED
IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
#endif

namespace waze::dx { inline void render_hud(); } // forward declare

// Minimal detour (no minhook dependency — raw byte patch)
// For production: use minhook or detours for cleaner hook management.

namespace waze::dx
{
    // Present signature: HRESULT __stdcall Present(IDXGISwapChain*, UINT, UINT)
    using fn_Present = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);

    inline fn_Present  o_Present   = nullptr;
    inline WNDPROC     o_WndProc   = nullptr;
    inline void**      g_vt        = nullptr;   // SwapChain vftable pointer

    // ── WndProc subclass for ImGui input ──────────────────────────────────

    inline LRESULT WINAPI h_WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
    {
        // INSERT: toggle HUD
        if (msg == WM_KEYDOWN && wp == VK_INSERT)
        {
            cfg::g_hud_open = !cfg::g_hud_open;
            return 0;
        }
        // HOME: panic
        if (msg == WM_KEYDOWN && wp == VK_HOME)
        {
            cfg::g_panic = true;
            return 0;
        }

        // Forward to ImGui when HUD open
        if (cfg::g_hud_open.load())
        {
            if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp))
                return 1;
        }

        return CallWindowProcW(o_WndProc, hwnd, msg, wp, lp);
    }

    // ── Hooked Present ────────────────────────────────────────────────────
    inline HRESULT WINAPI h_Present(IDXGISwapChain* swap, UINT sync, UINT flags)
    {
        // One-time init
        if (!esp::g_imgui_ok)
        {
            ID3D11Device* dev = nullptr;
            swap->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev));
            if (dev)
            {
                dev->GetImmediateContext(&esp::g_ctx);
                esp::g_device = dev;

                DXGI_SWAP_CHAIN_DESC sd{};
                swap->GetDesc(&sd);
                esp::g_hwnd = sd.OutputWindow;

                // Create RTV
                ID3D11Texture2D* back = nullptr;
                swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back));
                if (back) {
                    dev->CreateRenderTargetView(back, nullptr, &esp::g_rtv);
                    back->Release();
                }

                // Get viewport size
                D3D11_VIEWPORT vp{};
                UINT nvp = 1;
                esp::g_ctx->RSGetViewports(&nvp, &vp);
                esp::g_vp = { vp.Width, vp.Height };

                esp::imgui_init(dev, esp::g_ctx, esp::g_hwnd);

                // Subclass WndProc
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

            // ── Draw ESP / Nametags (background, always) ──────────────────
            auto pd = jvm::get_local_player();
            if (pd) esp::render_esp(*pd);

            // ── HUD window ────────────────────────────────────────────────
            if (cfg::g_hud_open)
                render_hud();

            ImGui::Render();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        return o_Present(swap, sync, flags);
    }

    // ── HUD window ────────────────────────────────────────────────────────
    inline void render_hud()
    {
        ImGui::SetNextWindowSize({ 420, 520 }, ImGuiCond_FirstUseEver);
        ImGui::Begin("Waze", nullptr, ImGuiWindowFlags_NoCollapse);

        if (ImGui::BeginTabBar("tabs"))
        {
            // ── Combat ────────────────────────────────────────────────────
            if (ImGui::BeginTabItem("Combat"))
            {
                auto& ka = cfg::killaura;
                ImGui::Checkbox("KillAura",      &ka.enabled);
                if (ka.enabled) {
                    ImGui::SliderFloat("Range",   &ka.range, 2.5f, 4.0f);
                    ImGui::SliderInt  ("CPS",     &ka.cps, 6, 20);
                    ImGui::SliderInt  ("CPS Jitter ms", &ka.cps_jitter_ms, 0, 8);
                    const char* prios[] = { "Nearest", "LowestHP", "LookingAt" };
                    ImGui::Combo("Priority",      &ka.target_prio, prios, 3);
                    ImGui::Checkbox("Swing Anim", &ka.swing_anim);
                    ImGui::Checkbox("Silent Rot", &ka.silent_rot);
                    if (!ka.silent_rot)
                        ImGui::SliderFloat("Smooth Speed", &ka.smooth_speed, 1.f, 20.f);
                    ImGui::Checkbox("Attack Invis",&ka.attack_invis);
                    ImGui::Separator();
                }

                auto& tp = cfg::tpaura;
                ImGui::Checkbox("TPAura", &tp.enabled);
                if (tp.enabled) {
                    ImGui::SliderInt("Max Targets",  &tp.max_targets, 1, 4);
                    ImGui::SliderInt("Burst Delay ms",&tp.burst_delay_ms, 1, 5);
                    ImGui::Checkbox("Auto Trigger",  &tp.auto_trigger);
                    ImGui::Separator();
                }

                auto& ac = cfg::autoclicker;
                ImGui::Checkbox("AutoClicker", &ac.enabled);
                if (ac.enabled) {
                    ImGui::SliderInt("LMB CPS",   &ac.lmb_cps, 1, 20);
                    ImGui::SliderInt("RMB CPS",   &ac.rmb_cps, 1, 20);
                    ImGui::SliderInt("Jitter ms", &ac.jitter_ms, 0, 10);
                    ImGui::Checkbox("Micro Move", &ac.micro_move);
                    ImGui::Checkbox("Only On Hold",&ac.only_on_hold);
                    ImGui::Separator();
                }

                auto& lc = cfg::lcmacro;
                ImGui::Checkbox("LClick Macro", &lc.enabled);
                if (lc.enabled) {
                    ImGui::SliderInt("Synth/Click", &lc.synth_per_click, 1, 4);
                    ImGui::SliderInt("Burst Window ms",&lc.burst_window_ms, 30, 100);
                }

                ImGui::EndTabItem();
            }

            // ── Movement ──────────────────────────────────────────────────
            if (ImGui::BeginTabItem("Movement"))
            {
                auto& sp = cfg::speed;
                ImGui::Checkbox("Speed", &sp.enabled);
                if (sp.enabled) {
                    const char* modes[] = { "BHop", "Speed", "Strafe" };
                    ImGui::Combo("Mode",         &sp.mode, modes, 3);
                    ImGui::SliderFloat("Multiplier",&sp.multiplier, 1.0f, 1.5f);
                    ImGui::SliderInt("BHop Jitter", &sp.bhop_jitter_tck, 0, 3);
                    ImGui::Separator();
                }

                auto& f = cfg::fly;
                ImGui::Checkbox("Fly", &f.enabled);
                if (f.enabled) {
                    const char* fmodes[] = { "Glide", "Bounce", "Creative" };
                    ImGui::Combo("Fly Mode",    &f.mode, fmodes, 3);
                    ImGui::SliderFloat("Glide Drop",&f.glide_drop, 0.01f, 0.10f);
                    ImGui::SliderFloat("Fly Speed", &f.fly_speed,  0.5f,  2.0f);
                    ImGui::Separator();
                }

                auto& sc = cfg::scaffold;
                ImGui::Checkbox("Scaffold", &sc.enabled);
                if (sc.enabled) {
                    const char* smodes[] = { "Silent", "Smooth", "Godbridge" };
                    ImGui::Combo("Scaffold Mode", &sc.mode, smodes, 3);
                    ImGui::SliderFloat("Rot Speed", &sc.rot_speed, 10.f, 50.f);
                    ImGui::SliderInt("Place Delay",  &sc.place_delay, 0, 3);
                    ImGui::Checkbox("Only Sneaking", &sc.only_sneaking);
                }

                ImGui::EndTabItem();
            }

            // ── Visuals ───────────────────────────────────────────────────
            if (ImGui::BeginTabItem("Visuals"))
            {
                auto& e = cfg::esp;
                ImGui::Checkbox("PlayerESP", &e.enabled);
                if (e.enabled) {
                    const char* bstyles[] = { "2D Box", "3D Box", "Skeleton", "Corner" };
                    ImGui::Combo("Box Style",   &e.box_style, bstyles, 4);
                    ImGui::SliderFloat("Max Dist (ESP)", &e.max_dist, 10.f, 100.f);
                    ImGui::Checkbox("Show Health", &e.show_health);
                    ImGui::Checkbox("Show Dist",   &e.show_dist);
                    ImGui::SliderFloat("Alpha",    &e.alpha, 0.3f, 1.0f);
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

            // ── Misc ──────────────────────────────────────────────────────
            if (ImGui::BeginTabItem("Misc"))
            {
                auto& rpc = cfg::discord;
                ImGui::Checkbox("Discord RPC",    &rpc.enabled);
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

    // ── Hook SwapChain Present via vftable patch ───────────────────────────
    // vftable[8] = Present.
    // No external hook library — raw pointer swap with VirtualProtect.
    inline bool hook_present()
    {
        // Create a dummy DX11 device + swap chain to get vftable pointer
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount       = 1;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.SampleDesc.Count  = 1;
        sd.Windowed          = TRUE;
        sd.OutputWindow      = GetForegroundWindow();
        if (!sd.OutputWindow) sd.OutputWindow = GetDesktopWindow();

        ID3D11Device*      dev    = nullptr;
        IDXGISwapChain*    swap   = nullptr;
        ID3D11DeviceContext* ctx  = nullptr;
        D3D_FEATURE_LEVEL  fl;

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION,
            &sd, &swap, &dev, &fl, &ctx);

        if (FAILED(hr) || !swap) return false;

        // Read vftable
        g_vt = *reinterpret_cast<void***>(swap);

        // Patch vt[8] (Present) with our hook
        DWORD old_prot;
        VirtualProtect(&g_vt[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &old_prot);
        o_Present = reinterpret_cast<fn_Present>(g_vt[8]);
        g_vt[8]   = reinterpret_cast<void*>(h_Present);
        VirtualProtect(&g_vt[8], sizeof(void*), old_prot, &old_prot);

        swap->Release();
        dev->Release();
        ctx->Release();
        return true;
    }

    inline void unhook_present()
    {
        if (!g_vt || !o_Present) return;
        DWORD op;
        VirtualProtect(&g_vt[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &op);
        g_vt[8] = reinterpret_cast<void*>(o_Present);
        VirtualProtect(&g_vt[8], sizeof(void*), op, &op);
    }
}
