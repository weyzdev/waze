// lang: C++20, file: rotation.hpp, target: Windows 11 x64, MSVC
// desc: Silent and smooth rotation — inject yaw/pitch into packets only, no visual snap

#pragma once
#include <cmath>
#include <algorithm>
#include <numbers>

namespace waze::rot
{
    struct Angles { float yaw, pitch; };
    struct Vec3   { float x, y, z; };

    constexpr float RAD = static_cast<float>(std::numbers::pi / 180.0);
    constexpr float DEG = static_cast<float>(180.0 / std::numbers::pi);

    // Clamp yaw to [-180, 180], pitch to [-90, 90]
    inline Angles clamp(Angles a)
    {
        while (a.yaw >  180.f) a.yaw -= 360.f;
        while (a.yaw < -180.f) a.yaw += 360.f;
        a.pitch = std::clamp(a.pitch, -90.f, 90.f);
        return a;
    }

    // Compute yaw/pitch to look from 'from' toward 'to'
    inline Angles look_at(Vec3 from, Vec3 to)
    {
        float dx = to.x - from.x;
        float dy = to.y - from.y;   // vertical
        float dz = to.z - from.z;
        float horiz = std::sqrtf(dx * dx + dz * dz);
        return clamp({
            std::atan2f(-dx, dz) * DEG,
            std::atan2f(-dy, horiz) * DEG
        });
    }

    // Angular delta (shortest path)
    inline float delta_yaw(float from, float to)
    {
        float d = to - from;
        while (d >  180.f) d -= 360.f;
        while (d < -180.f) d += 360.f;
        return d;
    }

    // ── Silent rotation ───────────────────────────────────────────────────
    // Returns the angles to embed in the outgoing packet ONLY.
    // The player's visual yaw/pitch remain unchanged.
    // Call this inside the packet-intercept hook before the packet is sent.
    struct SilentRot
    {
        bool  active        = false;
        Angles injected     = {};     // angles to put in packet
        Angles original     = {};     // player's real look (restore after packet)

        void set_target(Vec3 from, Vec3 to)
        {
            injected = look_at(from, to);
            active   = true;
        }

        void clear() { active = false; }
    };

    // ── Smooth rotation ───────────────────────────────────────────────────
    // Gradually moves the player's visual yaw/pitch toward target.
    // Call tick() each game tick, read current() for the value to apply.
    struct SmoothRot
    {
        Angles current_  = {};
        Angles target_   = {};
        float  speed_dpt = 8.f;   // degrees per tick
        bool   active    = false;

        void set_target(Vec3 from, Vec3 to, float deg_per_tick)
        {
            target_   = look_at(from, to);
            speed_dpt = deg_per_tick;
            active    = true;
        }

        // Returns true when target reached
        bool tick(Angles& visual)
        {
            if (!active) return true;

            float dy = delta_yaw(visual.yaw,   target_.yaw);
            float dp = target_.pitch - visual.pitch;

            if (std::fabsf(dy) <= speed_dpt && std::fabsf(dp) <= speed_dpt)
            {
                visual = target_;
                active = false;
                return true;
            }
            visual.yaw   += std::clamp(dy, -speed_dpt, speed_dpt);
            visual.pitch += std::clamp(dp, -speed_dpt, speed_dpt);
            visual = clamp(visual);
            return false;
        }

        Angles current() const { return current_; }
    };
}
