// lang: C++20, file: movement.hpp, target: Windows 11 x64, MSVC
// desc: Speed (bhop/speed/strafe), Fly (glide/bounce/creative), TPAura

#pragma once
#include "config.hpp"
#include "jvm_bridge.hpp"
#include <chrono>
#include <cmath>
#include <numbers>
#include <thread>

namespace waze::features
{
    using clk = std::chrono::steady_clock;
    using ms  = std::chrono::milliseconds;

    // ── Speed ─────────────────────────────────────────────────────────────
    struct Speed
    {
        int   bhop_jitter_ticks = 0;
        int   strafe_counter    = 0;
        bool  last_on_ground    = false;

        void tick()
        {
            if (cfg::g_panic || !cfg::speed.enabled) return;

            auto pd = jvm::get_local_player();
            if (!pd) return;

            auto& sp = cfg::speed;

            switch (sp.mode)
            {
            case 0:  // BHop
            {
                // Jump the moment we land — within 1–2 tick jitter
                bool just_landed = pd->onGround && !last_on_ground;
                last_on_ground   = pd->onGround;

                if (just_landed)
                {
                    int jitter = sp.bhop_jitter_tck;
                    int delay  = jitter > 0 ? cfg::rand_int(0, jitter) : 0;
                    if (delay == 0)
                    {
                        // Send jump immediately: set motionY and clear onGround
                        jvm::set_player_motion(pd->obj, pd->motX, 0.42, pd->motZ);
                    }
                    // delay > 0: skip this tick, fire next tick (simplification)
                }
                break;
            }

            case 1:  // Direct speed — multiply horizontal motion
            {
                float mult   = sp.multiplier;
                double speed = std::sqrt(pd->motX * pd->motX + pd->motZ * pd->motZ);
                if (speed > 0.001)
                {
                    double nx = pd->motX / speed * speed * mult;
                    double nz = pd->motZ / speed * speed * mult;
                    jvm::set_player_motion(pd->obj, nx, pd->motY, nz);
                }
                break;
            }

            case 2:  // Strafe — alternate A/D synthetic inputs + slight speed boost
            {
                // We only manipulate motion here; actual key injection is OS-level
                // and would require a separate input hook. For JVM Minecraft,
                // modifying motionX/motionZ directly is cleaner.
                strafe_counter++;
                int period = cfg::rand_int(3, 7);
                float mult = sp.multiplier;
                double sign = ((strafe_counter / period) % 2 == 0) ? 1.0 : -1.0;

                // Apply sideways boost in alternating direction
                float yaw_rad = pd->yaw * static_cast<float>(std::numbers::pi / 180.0);
                double side_x = std::cos(yaw_rad) * sign * 0.1 * mult;
                double side_z = std::sin(yaw_rad) * sign * 0.1 * mult;

                jvm::set_player_motion(pd->obj,
                    pd->motX + side_x,
                    pd->motY,
                    pd->motZ + side_z);
                break;
            }
            }
        }
    };

    // ── Fly ───────────────────────────────────────────────────────────────
    struct Fly
    {
        int tick_count = 0;

        void tick()
        {
            if (cfg::g_panic || !cfg::fly.enabled) return;

            auto pd = jvm::get_local_player();
            if (!pd) return;

            auto& f = cfg::fly;
            tick_count++;

            switch (f.mode)
            {
            case 0:  // Glide — tiny constant Y descent, horizontal free
            {
                // Set Y motion to -glide_drop (slight fall), clear gravity accumulation
                // onGround set TRUE every 2nd tick to avoid "floating" flag
                double ny = -static_cast<double>(f.glide_drop);
                jvm::set_player_motion(pd->obj,
                    pd->motX * f.fly_speed,
                    ny,
                    pd->motZ * f.fly_speed);

                // Every 2nd tick send onGround=true (packet-level)
                // See packet_hook.hpp: C03PacketPlayer.onGround overwrite
                break;
            }

            case 1:  // Bounce — alternating +Y / -Y to maintain altitude
            {
                double ny;
                if ((tick_count % 2) == 0)
                    ny =  0.42;   // jump impulse
                else
                    ny = -0.08;   // slight fall

                // Hard cap: never keep same Y > 5 consecutive ticks
                // (embedded in the bounce pattern itself)
                jvm::set_player_motion(pd->obj,
                    pd->motX * f.fly_speed,
                    ny,
                    pd->motZ * f.fly_speed);
                break;
            }

            case 2:  // Creative-style — zero Y motion, ascend with SPACE via jump hack
            {
                // If space held: inject +Y
                bool space_held = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
                bool shift_held = (GetAsyncKeyState(VK_SHIFT)  & 0x8000) != 0;
                double ny = 0.0;
                if (space_held) ny =  0.15 * f.fly_speed;
                if (shift_held) ny = -0.15 * f.fly_speed;

                jvm::set_player_motion(pd->obj,
                    pd->motX * f.fly_speed,
                    ny,
                    pd->motZ * f.fly_speed);
                break;
            }
            }
        }
    };

    // ── TPAura ────────────────────────────────────────────────────────────
    struct TPAura
    {
        clk::time_point last_burst;

        // Collect nearby targets (reuses KillAura logic, simplified)
        // Returns list of positions within range
        struct Target { double x, y, z; jobject obj; float dist; };

        std::vector<Target> collect(const jvm::PlayerData& pd)
        {
            std::vector<Target> out;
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

            jclass    lc  = jvm::safe_find_class("java/util/List");
            jmethodID sz  = lc ? jvm::g_env->GetMethodID(lc, "size", "()I")                    : nullptr;
            jmethodID gt  = lc ? jvm::g_env->GetMethodID(lc, "get",  "(I)Ljava/lang/Object;")  : nullptr;
            jvm::clear_exception();
            if (!sz || !gt) return out;

            jclass epc = jvm::safe_find_class(jvm::CLS_ENTITY_PLAYER);
            if (!epc) return out;

            jint n = jvm::g_env->CallIntMethod(list, sz);
            jvm::clear_exception();
            const float range = cfg::killaura.range;

            for (jint i = 0; i < n; i++)
            {
                jobject ent = jvm::g_env->CallObjectMethod(list, gt, i);
                jvm::clear_exception();
                if (!ent) continue;

                bool is_player = jvm::g_env->IsInstanceOf(ent, epc);
                jvm::clear_exception();
                if (!is_player) continue;

                double ex = jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_X);
                double ey = jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_Y);
                double ez = jvm::get_field_double(ent, jvm::CLS_ENTITY_PLAYER, jvm::FLD_POS_Z);

                float dx = static_cast<float>(ex - pd.x);
                float dy = static_cast<float>(ey - pd.y);
                float dz = static_cast<float>(ez - pd.z);
                float d  = std::sqrt(dx*dx + dy*dy + dz*dz);

                if (d < 0.5f || d > range) continue;
                out.push_back({ ex, ey, ez, ent, d });
            }

            // Sort nearest first
            std::sort(out.begin(), out.end(), [](auto& a, auto& b){ return a.dist < b.dist; });
            return out;
        }

        void tick()
        {
            if (cfg::g_panic || !cfg::tpaura.enabled) return;

            auto& tp = cfg::tpaura;

            // Check ping gate (requires network ping — approximate or skip for now)
            // Real impl: read NetworkManager.getDebugInfo() via JNI, parse ping value
            // For now: always proceed (set min_ping_ms = 0 to disable gate)

            auto now  = clk::now();
            int64_t d = std::chrono::duration_cast<ms>(now - last_burst).count();
            if (d < 500) return;  // 500ms cooldown between bursts

            auto pd = jvm::get_local_player();
            if (!pd) return;

            auto targets = collect(*pd);
            if (targets.empty()) return;

            int max_t = (std::min)(tp.max_targets, static_cast<int>(targets.size()));
            double orig_x = pd->x, orig_y = pd->y, orig_z = pd->z;

            // Burst: for each target, spoof position → attack → restore
            for (int i = 0; i < max_t; i++)
            {
                auto& t = targets[i];

                // Spoof position to target's position
                jvm::set_player_pos(pd->obj, t.x, t.y, t.z);

                // Attack (PlayerController.attackEntity)
                jobject mc = jvm::get_static_obj(jvm::CLS_MINECRAFT, jvm::FLD_MC_INSTANCE,
                                                 "Lnet/minecraft/client/Minecraft;");
                if (mc)
                {
                    jobject ctrl_obj = jvm::get_field_obj(mc, jvm::CLS_MINECRAFT,
                                                    "playerController",
                                                    "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
                    if (ctrl_obj)
                    {
                        jclass    pcc = jvm::safe_find_class(
                                           "net/minecraft/client/multiplayer/PlayerControllerMP");
                        jmethodID atk = pcc ? jvm::g_env->GetMethodID(pcc, "attackEntity",
                            "(Lnet/minecraft/entity/player/EntityPlayer;"
                            "Lnet/minecraft/entity/Entity;)V") : nullptr;
                        jvm::clear_exception();
                        if (atk) jvm::g_env->CallVoidMethod(ctrl_obj, atk, pd->obj, t.obj);
                        jvm::clear_exception();
                    }
                }

                // Burst delay between targets
                if (tp.burst_delay_ms > 0)
                    std::this_thread::sleep_for(ms(tp.burst_delay_ms));
            }

            // Restore original position
            jvm::set_player_pos(pd->obj, orig_x, orig_y, orig_z);
            last_burst = clk::now();
        }
    };

    inline Speed    g_speed;
    inline Fly      g_fly;
    inline TPAura   g_tpaura;
}
