// lang: C++17, file: killaura.hpp, target: Windows 11 x64, MSVC
// desc: KillAura — silent rotation, CPS jitter, velocity reduction, swing packet

#pragma once
#include "config.hpp"
#include "rotation.hpp"
#include "jvm_bridge.hpp"
#include <chrono>
#include <cmath>

namespace waze::features
{
    using clock_t = std::chrono::steady_clock;
    using ms_t    = std::chrono::milliseconds;
    using tp_t    = clock_t::time_point;

    struct KillAura
    {
        rot::SilentRot  silent_rot;
        rot::SmoothRot  smooth_rot;
        tp_t            last_attack;
        bool            initialized = false;

        // ── Cached JNI handles ────────────────────────────────────────────
        jclass     c_ep          = nullptr;
        jclass     c_pctrl       = nullptr;
        jmethodID  m_swing       = nullptr;
        jmethodID  m_attack      = nullptr;
        bool       jni_resolved  = false;

        void resolve_jni()
        {
            if (!jvm::g_env || jni_resolved) return;
            c_ep    = jvm::safe_find_class(jvm::CLS_ENTITY_PLAYER);
            c_pctrl = jvm::safe_find_class(
                          "net/minecraft/client/multiplayer/PlayerControllerMP");
            if (c_ep) {
                m_swing = jvm::g_env->GetMethodID(c_ep, "swingItem", "()V");
                jvm::clear_exception();
            }
            if (c_pctrl) {
                // No space before 'L' — JNI descriptor must be exact
                m_attack = jvm::g_env->GetMethodID(c_pctrl, "attackEntity",
                    "(Lnet/minecraft/entity/player/EntityPlayer;"
                    "Lnet/minecraft/entity/Entity;)V");
                jvm::clear_exception();
            }
            jni_resolved = (c_ep && c_pctrl && m_swing && m_attack);
        }

        // ── Entity struct pulled from JVM entity list ─────────────────────
        struct Entity {
            jobject obj;
            rot::Vec3 pos;
            float  health;
            float  dist;
            bool   is_player;
        };

        // ── Collect nearby entities from world entity list ─────────────────
        // OFFSET — loadedEntityList field name changes per build
        std::vector<Entity> collect_entities(rot::Vec3 from)
        {
            std::vector<Entity> out;
            if (!jvm::g_env) return out;

            jobject mc = jvm::get_static_obj(jvm::CLS_MINECRAFT, jvm::FLD_MC_INSTANCE,
                                             "Lnet/minecraft/client/Minecraft;");
            if (!mc) return out;

            jobject world = jvm::get_field_obj(mc, jvm::CLS_MINECRAFT, jvm::FLD_WORLD,
                                               "Lnet/minecraft/world/World;");
            if (!world) return out;

            jclass   wc  = jvm::safe_find_class(jvm::CLS_WORLD);
            jfieldID lf  = wc ? jvm::g_env->GetFieldID(wc, jvm::FLD_ENTITY_LIST,
                                                        "Ljava/util/List;") : nullptr;
            if (!lf) { jvm::clear_exception(); return out; }

            jobject list = jvm::g_env->GetObjectField(world, lf);
            jvm::clear_exception();
            if (!list) return out;

            jclass    listcls = jvm::safe_find_class("java/util/List");
            jmethodID sizeMid = listcls ? jvm::g_env->GetMethodID(listcls, "size", "()I")                   : nullptr;
            jmethodID getMid  = listcls ? jvm::g_env->GetMethodID(listcls, "get",  "(I)Ljava/lang/Object;") : nullptr;
            jvm::clear_exception();
            if (!sizeMid || !getMid) return out;

            // Cache entity player class outside the loop
            jclass epc = jvm::safe_find_class(jvm::CLS_ENTITY_PLAYER);
            if (!epc) return out;

            jint count = jvm::g_env->CallIntMethod(list, sizeMid);
            jvm::clear_exception();
            const float range = cfg::killaura.range;

            for (jint i = 0; i < count; i++)
            {
                jobject ent = jvm::g_env->CallObjectMethod(list, getMid, i);
                jvm::clear_exception();
                if (!ent) continue;

                bool is_pl = jvm::g_env->IsInstanceOf(ent, epc);
                jvm::clear_exception();

                Entity e;
                e.obj       = ent;
                e.is_player = is_pl;
                e.pos.x     = static_cast<float>(
                                  jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_X));
                e.pos.y     = static_cast<float>(
                                  jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_Y));
                e.pos.z     = static_cast<float>(
                                  jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_Z));
                e.health    = jvm::get_field_float(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_HEALTH);

                float dx = e.pos.x - from.x;
                float dy = e.pos.y - from.y;
                float dz = e.pos.z - from.z;
                e.dist   = std::sqrtf(dx*dx + dy*dy + dz*dz);

                if (e.dist < 0.5f) continue;  // skip self
                if (e.dist > range) continue;
                if (!cfg::killaura.attack_invis && e.health <= 0.f) continue;

                out.push_back(e);
            }
            return out;
        }

        // ── Sort by priority ──────────────────────────────────────────────
        Entity* pick_target(std::vector<Entity>& ents)
        {
            if (ents.empty()) return nullptr;
            int prio = cfg::killaura.target_prio;
            std::sort(ents.begin(), ents.end(), [prio](const Entity& a, const Entity& b) {
                if (prio == 1) return a.health < b.health;   // LowestHP
                return a.dist < b.dist;                       // Nearest (default + LookingAt fallback)
            });
            return &ents.front();
        }

        // ── CPS interval with Gaussian jitter ────────────────────────────
        int64_t attack_interval_ms()
        {
            int cps     = cfg::killaura.cps;
            int jitter  = cfg::killaura.cps_jitter_ms;
            double base = 1000.0 / static_cast<double>(cps);
            double j    = cfg::gauss(0.0, static_cast<double>(jitter) / 2.0);
            return static_cast<int64_t>((std::max)(10.0, base + j));
        }

        // ── Send swing packet ─────────────────────────────────────────────
        void send_swing(jobject player)
        {
            if (!jvm::g_env || !cfg::killaura.swing_anim || !m_swing) return;
            jvm::g_env->CallVoidMethod(player, m_swing);
            jvm::clear_exception();
        }

        // ── Attack entity ─────────────────────────────────────────────────
        // Calls PlayerController.attackEntity(player, target)
        void attack_entity(jobject player, jobject target)
        {
            if (!jvm::g_env || !m_attack) return;

            jobject mc = jvm::get_static_obj(jvm::CLS_MINECRAFT, jvm::FLD_MC_INSTANCE,
                                             "Lnet/minecraft/client/Minecraft;");
            if (!mc) return;

            jobject pc = jvm::get_field_obj(mc, jvm::CLS_MINECRAFT,
                                            "playerController",
                                            "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
            if (!pc) return;

            jvm::g_env->CallVoidMethod(pc, m_attack, player, target);
            jvm::clear_exception();
        }

        // ── Tick — call each game tick ────────────────────────────────────
        void tick()
        {
            if (cfg::g_panic || !cfg::killaura.enabled) return;

            resolve_jni();

            auto now     = clock_t::now();
            int64_t diff = std::chrono::duration_cast<ms_t>(now - last_attack).count();
            if (diff < attack_interval_ms()) return;

            auto pd = jvm::get_local_player();
            if (!pd) return;

            rot::Vec3 from = { static_cast<float>(pd->x),
                               static_cast<float>(pd->y + 1.62f),   // eye height
                               static_cast<float>(pd->z) };

            auto ents   = collect_entities(from);
            auto target = pick_target(ents);
            if (!target) return;

            // Silent rotation: compute angles, embed in attack packet only
            if (cfg::killaura.silent_rot)
            {
                silent_rot.set_target(from, target->pos);
                // The packet hook reads silent_rot.injected and overwrites
                // yaw/pitch fields in the outgoing C02PacketUseEntity before send.
                // See packet_hook.hpp for the intercept.
            }
            else
            {
                // Smooth visual rotation
                rot::Angles visual = { pd->yaw, pd->pitch };
                smooth_rot.set_target(from, target->pos, cfg::killaura.smooth_speed);
                smooth_rot.tick(visual);
                jvm::set_player_look(pd->obj, visual.yaw, visual.pitch);
            }

            send_swing(pd->obj);
            attack_entity(pd->obj, target->obj);
            last_attack = now;
        }

        // ── Velocity reduction (hook incoming S12PacketEntityVelocity) ────
        // safe_h: 0.8–1.0 horizontal retain (1.0 = full knockback, 0.0 = none)
        // keep vertical unchanged — zero vertical is a CRC flag
        void on_velocity_packet(double& vx, double& vy, double& vz)
        {
            if (!cfg::killaura.enabled) return;
            const float h_reduce = 0.25f;  // keep 25% horizontal — tune in HUD
            vx *= h_reduce;
            vz *= h_reduce;
            // vy unchanged
        }
    };

    inline KillAura g_killaura;
}
