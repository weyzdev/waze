// lang: C++17, file: esp.hpp, target: Windows 11 x64, MSVC
// desc: PlayerESP and Nametags — DirectX 11 overlay via IDXGISwapChain::Present hook
//       ImGui draw calls: boxes, health bars, nametags through walls.
//
// BUILD: link against d3d11.lib, dxgi.lib, imgui (source files in project).
// ImGui: https://github.com/ocornut/imgui — copy imgui*.cpp/hpp + backends:
//   imgui_impl_dx11.cpp, imgui_impl_win32.cpp

#pragma once
#include "config.hpp"
#include "jvm_bridge.hpp"
#include <d3d11.h>
#if defined(__MINGW32__) || defined(__MINGW64__)
#  include <directxmath.h>
#else
#  include <DirectXMath.h>
#endif
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <vector>
#include <algorithm>
#include <cmath>
#include <string>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace waze::esp
{
    // ── DX11 state ────────────────────────────────────────────────────────
    inline ID3D11Device*           g_device    = nullptr;
    inline ID3D11DeviceContext*    g_ctx       = nullptr;
    inline IDXGISwapChain*         g_swap      = nullptr;
    inline ID3D11RenderTargetView* g_rtv       = nullptr;
    inline HWND                    g_hwnd      = nullptr;
    inline bool                    g_imgui_ok  = false;

    // ── Viewport / projection (read from DX state each frame) ────────────
    struct Viewport { float w, h; };
    inline Viewport g_vp;

    // ── World-to-screen ───────────────────────────────────────────────────
    // Projects a 3D world point to 2D screen space.
    // Uses DX projection matrix read from constant buffer — approximate here
    // with a manual perspective projection using known Minecraft FOV (70°).
    // Real impl: read D3D11 cbuffer from vertex shader for exact matrix.
    inline bool world_to_screen(DirectX::XMFLOAT3 world,
                                 DirectX::XMFLOAT3 cam,
                                 float cam_yaw, float cam_pitch,
                                 float fov_deg,
                                 ImVec2& out)
    {
        using namespace DirectX;

        constexpr float kPi = 3.14159265358979323846f;
        float yaw_r   = cam_yaw   * (kPi / 180.f);
        float pitch_r = cam_pitch * (kPi / 180.f);

        // Forward vector
        float fx = -std::sin(yaw_r) * std::cos(pitch_r);
        float fy = -std::sin(pitch_r);
        float fz =  std::cos(yaw_r) * std::cos(pitch_r);

        float dx = world.x - cam.x;
        float dy = world.y - cam.y;
        float dz = world.z - cam.z;

        // Right and up vectors
        float rx = std::cos(yaw_r), rz = std::sin(yaw_r);
        float dot_f  = dx*fx + dy*fy + dz*fz;
        if (dot_f <= 0.1f) return false;  // behind camera

        float dot_r  = dx*rx + dz*rz;
        float dot_u  = -(dx*(fy*rz - fz*0.f) + dy*(fz*rx - fx*rz) + dz*(fx*0.f - fy*rx));
        // simplified up: dot with world-up cross forward
        // For accuracy replace with full view matrix — this is sufficient for boxes

        float fov_rad = fov_deg * (kPi / 180.f);
        float scale   = (g_vp.w / 2.f) / std::tan(fov_rad / 2.f);

        out.x = g_vp.w / 2.f + dot_r * scale / dot_f;
        out.y = g_vp.h / 2.f - dot_u * scale / dot_f;   // Y flipped

        return out.x >= 0 && out.x <= g_vp.w &&
               out.y >= 0 && out.y <= g_vp.h;
    }

    // ── Entity data for rendering ─────────────────────────────────────────
    struct EntRender {
        float x, y, z;    // feet
        float health;
        std::string name;
        float dist;
    };

    // ── Collect render list from JVM ──────────────────────────────────────
    inline std::vector<EntRender> collect_render_list(const jvm::PlayerData& local)
    {
        std::vector<EntRender> out;
        if (!jvm::g_env) return out;

        jobject mc = jvm::get_static_obj(jvm::CLS_MINECRAFT, jvm::FLD_MC_INSTANCE,
                                         "Lnet/minecraft/client/Minecraft;");
        if (!mc) return out;
        jobject world = jvm::get_field_obj(mc, jvm::CLS_MINECRAFT, jvm::FLD_WORLD,
                                           "Lnet/minecraft/world/World;");
        if (!world) return out;

        jclass  wc   = jvm::safe_find_class(jvm::CLS_WORLD);
        jfieldID lf  = wc ? jvm::g_env->GetFieldID(wc, jvm::FLD_ENTITY_LIST,
                                                    "Ljava/util/List;") : nullptr;
        if (!lf) { jvm::clear_exception(); return out; }

        jobject list = jvm::g_env->GetObjectField(world, lf);
        jvm::clear_exception();
        if (!list) return out;

        // Cache class and method handles outside the loop
        jclass    lc  = jvm::safe_find_class("java/util/List");
        jmethodID sz  = lc ? jvm::g_env->GetMethodID(lc, "size", "()I")          : nullptr;
        jmethodID gt  = lc ? jvm::g_env->GetMethodID(lc, "get",  "(I)Ljava/lang/Object;") : nullptr;
        jvm::clear_exception();
        if (!sz || !gt) return out;

        jclass epc = jvm::safe_find_class(jvm::CLS_ENTITY_PLAYER);
        if (!epc) return out;

        jint n = jvm::g_env->CallIntMethod(list, sz);
        jvm::clear_exception();

        for (jint i = 0; i < n; i++)
        {
            jobject ent = jvm::g_env->CallObjectMethod(list, gt, i);
            jvm::clear_exception();
            if (!ent) continue;

            if (!jvm::g_env->IsInstanceOf(ent, epc)) { jvm::clear_exception(); continue; }

            EntRender er;
            er.x      = static_cast<float>(jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_X));
            er.y      = static_cast<float>(jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_Y));
            er.z      = static_cast<float>(jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_Z));
            er.health = jvm::get_field_float(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_HEALTH);

            float dx = er.x - static_cast<float>(local.x);
            float dz = er.z - static_cast<float>(local.z);
            er.dist  = std::sqrt(dx*dx + dz*dz);

            if (er.dist < 0.5f) continue;  // skip self
            if (er.dist > cfg::esp.max_dist) continue;

            // Name: getGameProfile().getName() — OFFSET
            // Simplified: use entity hashCode as placeholder; replace with actual JNI call
            er.name = "Player";   // OFFSET — rederive getName() call

            out.push_back(er);
        }
        return out;
    }

    // ── Draw 2D bounding box ──────────────────────────────────────────────
    inline void draw_box(ImDrawList* dl, ImVec2 top, ImVec2 bot, ImU32 col)
    {
        dl->AddRect(top, bot, col, 0.f, 0, 1.5f);
    }

    // ── Draw health bar beside box ────────────────────────────────────────
    inline void draw_health_bar(ImDrawList* dl, ImVec2 top, ImVec2 bot, float hp, float max_hp = 20.f)
    {
        float ratio  = std::clamp(hp / max_hp, 0.f, 1.f);
        float bar_w  = 3.f;
        ImVec2 bg_tl = { top.x - bar_w - 2.f, top.y };
        ImVec2 bg_br = { top.x - 2.f, bot.y };
        ImVec2 hp_br = { bg_br.x, bg_tl.y + (bg_br.y - bg_tl.y) * (1.f - ratio) };

        dl->AddRectFilled(bg_tl, bg_br, IM_COL32(0, 0, 0, 180));
        ImU32 hp_col = ratio > 0.5f
            ? IM_COL32(0, 255, 0, 220)
            : ratio > 0.25f
                ? IM_COL32(255, 180, 0, 220)
                : IM_COL32(255, 50, 50, 220);
        dl->AddRectFilled({ bg_tl.x, hp_br.y }, bg_br, hp_col);
    }

    // ── Render ESP + Nametags ─────────────────────────────────────────────
    // Called from Present hook inside ImGui frame (between NewFrame and Render).
    inline void render_esp(const jvm::PlayerData& local)
    {
        if (!cfg::esp.enabled && !cfg::nametags.enabled) return;

        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        auto& e  = cfg::esp;
        auto& nt = cfg::nametags;

        auto ents = collect_render_list(local);

        // Player eye position (camera origin)
        DirectX::XMFLOAT3 cam = {
            static_cast<float>(local.x),
            static_cast<float>(local.y + 1.62f),
            static_cast<float>(local.z)
        };

        for (auto& er : ents)
        {
            // Box: project feet (y) and head (y+1.8) + width (±0.3)
            if (e.enabled && er.dist <= e.max_dist)
            {
                ImVec2 screen_head, screen_feet;
                bool ok_h = world_to_screen({ er.x, er.y + 1.8f, er.z }, cam,
                                             local.yaw, local.pitch, 70.f, screen_head);
                bool ok_f = world_to_screen({ er.x, er.y, er.z }, cam,
                                             local.yaw, local.pitch, 70.f, screen_feet);

                if (ok_h && ok_f)
                {
                    float height = screen_feet.y - screen_head.y;
                    float width  = height / 2.f;
                    ImVec2 tl = { screen_head.x - width / 2.f, screen_head.y };
                    ImVec2 br = { screen_head.x + width / 2.f, screen_feet.y };

                    // Health-based color
                    float ratio = std::clamp(er.health / 20.f, 0.f, 1.f);
                    ImU32 col   = IM_COL32(
                        static_cast<int>((1.f - ratio) * 255),
                        static_cast<int>(ratio * 255),
                        50,
                        static_cast<int>(e.alpha * 255));

                    draw_box(dl, tl, br, col);

                    if (e.show_health)
                        draw_health_bar(dl, tl, br, er.health);

                    if (e.show_dist)
                    {
                        char dist_str[32];
                        snprintf(dist_str, sizeof(dist_str), "%.0fm", er.dist);
                        dl->AddText({ tl.x, br.y + 2.f }, IM_COL32(255,255,255,200), dist_str);
                    }
                }
            }

            // Nametags
            if (nt.enabled && er.dist <= nt.render_dist)
            {
                ImVec2 screen_name;
                bool ok = world_to_screen({ er.x, er.y + 2.1f, er.z }, cam,
                                           local.yaw, local.pitch, 70.f, screen_name);
                if (ok || nt.through_walls)
                {
                    // Through-walls: project without occlusion check (we always draw)
                    if (!ok)
                    {
                        // Clamp to screen edge
                        screen_name = { g_vp.w / 2.f, 20.f };
                    }

                    std::string label = er.name;
                    if (nt.show_hp)
                    {
                        char hp[16]; snprintf(hp, sizeof(hp), " %.0fhp", er.health);
                        label += hp;
                    }

                    ImVec2 ts = ImGui::CalcTextSize(label.c_str());
                    float scale = nt.font_scale;
                    ImVec2 tl = { screen_name.x - ts.x * scale / 2.f,
                                  screen_name.y - ts.y * scale / 2.f };

                    if (nt.bg_box)
                        dl->AddRectFilled({ tl.x - 2.f, tl.y - 1.f },
                                          { tl.x + ts.x * scale + 2.f, tl.y + ts.y * scale + 1.f },
                                          IM_COL32(0, 0, 0, 160));

                    dl->AddText(tl, IM_COL32(255, 255, 255, 230), label.c_str());
                }
            }
        }
    }

    // ── InitDX / Present hook setup — see dx_hook.hpp ────────────────────
    // ImGui init called once from Present hook (first call sets g_imgui_ok = true).
    inline void imgui_init(ID3D11Device* dev, ID3D11DeviceContext* ctx, HWND hwnd)
    {
        if (g_imgui_ok) return;
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGui::StyleColorsDark();
        ImGui_ImplWin32_Init(hwnd);
        ImGui_ImplDX11_Init(dev, ctx);
        g_imgui_ok = true;
    }
}
