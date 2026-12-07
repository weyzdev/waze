// lang: C++20, file: dx_hook.hpp, target: Windows 11 x64, MSVC
// desc: Present hook via CreateSwapChain intercept — catches CraftRise's own
//       SwapChain pointer at creation time, patches vftable[8] on that instance.
//       No dummy device created. Zero GPU conflict.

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

#ifndef IMGUI_IMPL_WIN32_WNDPROC_DECLARED
#define IMGUI_IMPL_WIN32_WNDPROC_DECLARED
IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);
#endif

namespace waze::dx { inline void render_hud(); }

namespace waze::dx
{
    using fn_Present         = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
    using fn_CreateSwapChain = HRESULT(WINAPI*)(IDXGIFactory*, IUnknown*,
                                                DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);

    inline fn_Present         o_Present         = nullptr;
    inline fn_CreateSwapChain o_CreateSwapChain = nullptr;
    inline WNDPROC            o_WndProc         = nullptr;
    inline void**             g_sc_vt           = nullptr; // SwapChain vftable
    inline void**             g_fac_vt          = nullptr; // Factory vftable
    inline bool               g_present_hooked  = false;

    // ── Patch helper ──────────────────────────────────────────────────────
    inline void vt_patch(void** vt, int slot, void* fn)
    {
        DWORD op;
        VirtualProtect(&vt[slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &op);
        vt[slot] = fn;
        VirtualProtect(&vt[slot], sizeof(void*), op, &op);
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
        // Guard: o_Present must be valid before we can trampoline.
        // This should never be nullptr if our hook fired correctly,
        // but crash-guard it anyway — a null trampoline kills the process.
        if (!o_Present) return S_OK;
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

            // Use cached player — never call JNI directly from the render thread.
            // tick_cache() on the worker thread refreshes this every ~50ms.
            auto cached = jvm::get_cached_player();
            if (cached)
            {
                // Reconstruct a PlayerData view from cache for esp::render_esp.
                jvm::PlayerData pd{};
                pd.x       = cached->x;   pd.y    = cached->y;   pd.z    = cached->z;
                pd.health  = cached->health;
                pd.motX    = cached->motX; pd.motY = cached->motY; pd.motZ = cached->motZ;
                pd.onGround = cached->onGround;
                pd.yaw     = cached->yaw;  pd.pitch = cached->pitch;
                pd.obj     = cached->obj;
                esp::render_esp(pd);
            }
            if (cfg::g_hud_open) render_hud();

            ImGui::Render();
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        return o_Present(swap, sync, flags);
    }

    // ── Hooked CreateSwapChain ────────────────────────────────────────────
    // Called once by CraftRise at startup. We intercept it, let it complete,
    // then patch Present on the real SwapChain vftable.
    inline HRESULT WINAPI h_CreateSwapChain(IDXGIFactory* fac, IUnknown* dev,
                                             DXGI_SWAP_CHAIN_DESC* desc,
                                             IDXGISwapChain** ppSwap)
    {
        HRESULT hr = o_CreateSwapChain(fac, dev, desc, ppSwap);

        if (SUCCEEDED(hr) && ppSwap && *ppSwap && !g_present_hooked)
        {
            // Patch Present on the real SwapChain
            g_sc_vt   = *reinterpret_cast<void***>(*ppSwap);
            o_Present = reinterpret_cast<fn_Present>(g_sc_vt[8]);
            vt_patch(g_sc_vt, 8, reinterpret_cast<void*>(h_Present));
            g_present_hooked = true;
        }

        return hr;
    }

    // ── Hook IDXGIFactory::CreateSwapChain ────────────────────────────────
    // 1. CreateDXGIFactory to get a real IDXGIFactory instance
    // 2. Read vftable[10] = CreateSwapChain
    // 3. Patch it with our hook
    // CraftRise will call CreateSwapChain (or CreateSwapChainForHwnd) during
    // window/renderer init — we intercept that call.
    inline bool hook_present()
    {
        IDXGIFactory* fac = nullptr;
        if (FAILED(CreateDXGIFactory(__uuidof(IDXGIFactory),
                                     reinterpret_cast<void**>(&fac))) || !fac)
            return false;

        g_fac_vt          = *reinterpret_cast<void***>(fac);
        o_CreateSwapChain = reinterpret_cast<fn_CreateSwapChain>(g_fac_vt[10]);
        vt_patch(g_fac_vt, 10, reinterpret_cast<void*>(h_CreateSwapChain));

        fac->Release(); // release our ref — vftable persists in dxgi.dll
        return true;
    }

    inline void unhook_present()
    {
        if (g_sc_vt && o_Present)
            vt_patch(g_sc_vt, 8, reinterpret_cast<void*>(o_Present));
        if (g_fac_vt && o_CreateSwapChain)
            vt_patch(g_fac_vt, 10, reinterpret_cast<void*>(o_CreateSwapChain));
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
                    ImGui::Combo("Box Style",      &e.box_style, bs, 4);
                    ImGui::SliderFloat("Max Dist", &e.max_dist, 10.f, 100.f);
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
