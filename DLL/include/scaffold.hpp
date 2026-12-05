// lang: C++17, file: scaffold.hpp, target: Windows 11 x64, MSVC
// desc: Scaffold — silent rotation block placement, swing packet, placement jitter

#pragma once
#include "config.hpp"
#include "rotation.hpp"
#include "jvm_bridge.hpp"
#include <chrono>
#include <cmath>

namespace waze::features
{
    struct Scaffold
    {
        rot::SilentRot  silent_rot;
        rot::SmoothRot  smooth_rot;
        int             tick_counter = 0;

        // ── Cached JNI handles — resolved once, reused every tick ────────
        // Resolving FindClass + GetMethodID on every tick acquires JVM-internal
        // locks that can deadlock against the render thread. Cache them.
        jclass     c_mc          = nullptr;
        jclass     c_ep          = nullptr;
        jmethodID  m_swing       = nullptr;
        jmethodID  m_right_click = nullptr;
        jmethodID  m_sneak       = nullptr;
        bool       jni_resolved  = false;

        void resolve_jni()
        {
            if (!jvm::g_env || jni_resolved) return;
            c_mc    = jvm::safe_find_class(jvm::CLS_MINECRAFT);
            c_ep    = jvm::safe_find_class(jvm::CLS_ENTITY_PLAYER);
            if (c_mc) {
                m_right_click = jvm::g_env->GetMethodID(c_mc, "rightClickMouse", "()V");
                jvm::clear_exception();
            }
            if (c_ep) {
                m_swing = jvm::g_env->GetMethodID(c_ep, "swingItem", "()V");
                jvm::clear_exception();
                m_sneak = jvm::g_env->GetMethodID(c_ep, "isSneaking", "()Z");
                jvm::clear_exception();
            }
            jni_resolved = (c_mc && c_ep && m_right_click && m_swing);
        }

        // ── Block face direction below player ─────────────────────────────
        // We want to place a block on the TOP face of the block beneath
        // the player's feet. Target position: player feet - 1 Y, face = UP (1).
        struct PlaceTarget {
            rot::Vec3 hit_vec;   // coords of block face to look at
        };

        PlaceTarget compute_place(const jvm::PlayerData& pd)
        {
            return { {
                static_cast<float>(pd.x),
                static_cast<float>(pd.y - 1.0),   // top face of block below
                static_cast<float>(pd.z)
            }};
        }

        // ── Check player is at edge (stepping over air) ───────────────────
        // Heuristic: horizontal motion > 0.1 blocks/tick AND y velocity <= 0.
        // Real check requires world block query via JNI — approximate here.
        bool is_bridging(const jvm::PlayerData& pd)
        {
            double horiz = std::sqrt(pd.motX * pd.motX + pd.motZ * pd.motZ);
            return horiz > 0.08;
        }

        // ── Send arm swing before placement ──────────────────────────────
        void send_swing(jobject player)
        {
            if (!jvm::g_env || !m_swing) return;
            jvm::g_env->CallVoidMethod(player, m_swing);
            jvm::clear_exception();
        }

        // ── Right-click (block placement) via PlayerController ────────────
        // OFFSET: rightClickMouse or sendUseItem depending on version
        void send_place(jobject player)
        {
            if (!jvm::g_env || !m_right_click || !c_mc) return;
            jobject mc = jvm::get_static_obj(jvm::CLS_MINECRAFT, jvm::FLD_MC_INSTANCE,
                                             "Lnet/minecraft/client/Minecraft;");
            if (!mc) return;
            jvm::g_env->CallVoidMethod(mc, m_right_click);
            jvm::clear_exception();
        }

        // ── Tick — call each game tick ────────────────────────────────────
        void tick()
        {
            if (cfg::g_panic || !cfg::scaffold.enabled) return;

            resolve_jni();
            if (!jni_resolved) return;

            auto& sc = cfg::scaffold;

            if (sc.only_sneaking)
            {
                auto pd = jvm::get_local_player();
                if (!pd) return;
                if (m_sneak && !jvm::g_env->CallBooleanMethod(pd->obj, m_sneak)) {
                    jvm::clear_exception();
                    return;
                }
                jvm::clear_exception();
            }

            // Placement jitter gate
            tick_counter++;
            int delay = sc.place_delay;
            if (delay > 0 && (tick_counter % (delay + 1)) != 0) return;

            auto pd = jvm::get_local_player();
            if (!pd) return;

            if (!is_bridging(*pd)) return;

            rot::Vec3 from = {
                static_cast<float>(pd->x),
                static_cast<float>(pd->y + 1.62f),
                static_cast<float>(pd->z)
            };

            auto pt = compute_place(*pd);

            if (sc.mode == 0)   // Silent
            {
                // Inject look at block face into placement packet only
                // packet_hook.hpp reads silent_rot.injected on C08PacketPlayerBlockPlacement
                silent_rot.set_target(from, pt.hit_vec);
            }
            else  // Smooth
            {
                rot::Angles visual = { pd->yaw, pd->pitch };
                smooth_rot.set_target(from, pt.hit_vec, sc.rot_speed);
                smooth_rot.tick(visual);
                jvm::set_player_look(pd->obj, visual.yaw, visual.pitch);
            }

            send_swing(pd->obj);
            send_place(pd->obj);
        }
    };

    inline Scaffold g_scaffold;
}
