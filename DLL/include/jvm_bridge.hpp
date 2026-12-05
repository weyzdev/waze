// lang: C++17, file: jvm_bridge.hpp, target: Windows 11 x64, MSVC
// desc: JVM bridge via JNI — attaches to running JVM, reflects Minecraft fields
// OFFSET: Craftrise obfuscates class/field names per build.
//   Rederive with: fernflower/CFR decompile of craftrise.jar, grep posX/posY pattern.
//   Update CLS_* and FLD_* constants below after each Craftrise update.

#pragma once
#include <windows.h>
#include <jni.h>
#include <string>
#include <optional>
#include <vector>
#include <atomic>
#include <mutex>

typedef jint(JNICALL* pJNI_GetCreatedJavaVMs)(JavaVM**, jsize, jsize*);

namespace waze::jvm
{
    inline JavaVM*  g_jvm    = nullptr;
    inline JNIEnv*  g_env    = nullptr;
    inline HMODULE  g_jvmdll = nullptr;

    // ── JNI exception drain — MUST call after every JNI call that can throw ──
    inline void clear_exception()
    {
        if (g_env && g_env->ExceptionCheck())
            g_env->ExceptionClear();
    }

    // ── Init ──────────────────────────────────────────────────────────────
    inline bool init()
    {
        g_jvmdll = GetModuleHandleA("jvm.dll");
        if (!g_jvmdll) return false;

        auto fn = reinterpret_cast<pJNI_GetCreatedJavaVMs>(
                      GetProcAddress(g_jvmdll, "JNI_GetCreatedJavaVMs"));
        if (!fn) return false;

        JavaVM* vms[1] = {};
        jsize count    = 0;
        if (fn(vms, 1, &count) != JNI_OK || count == 0) return false;

        g_jvm = vms[0];

        JNIEnv* env = nullptr;
        jint res = g_jvm->AttachCurrentThread(reinterpret_cast<void**>(&env), nullptr);
        if (res != JNI_OK) return false;

        g_env = env;
        return true;
    }

    inline void detach()
    {
        if (g_jvm) g_jvm->DetachCurrentThread();
    }

    // ── Safe wrappers — drain exception on every call ─────────────────────

    inline jclass safe_find_class(const char* cls)
    {
        if (!g_env || !cls) return nullptr;
        jclass c = g_env->FindClass(cls);
        if (g_env->ExceptionCheck()) { g_env->ExceptionClear(); return nullptr; }
        return c;
    }

    inline jobject get_static_obj(const char* cls, const char* field, const char* sig)
    {
        jclass c = safe_find_class(cls);
        if (!c) return nullptr;
        jfieldID f = g_env->GetStaticFieldID(c, field, sig);
        if (!f) { clear_exception(); return nullptr; }
        jobject r = g_env->GetStaticObjectField(c, f);
        clear_exception();
        return r;
    }

    inline jobject get_field_obj(jobject obj, const char* cls,
                                  const char* field, const char* sig)
    {
        if (!obj) return nullptr;
        jclass c = safe_find_class(cls);
        if (!c) return nullptr;
        jfieldID f = g_env->GetFieldID(c, field, sig);
        if (!f) { clear_exception(); return nullptr; }
        jobject r = g_env->GetObjectField(obj, f);
        clear_exception();
        return r;
    }

    inline float get_field_float(jobject obj, const char* cls, const char* field)
    {
        if (!obj) return 0.f;
        jclass c = safe_find_class(cls);
        if (!c) return 0.f;
        jfieldID f = g_env->GetFieldID(c, field, "F");
        if (!f) { clear_exception(); return 0.f; }
        float r = g_env->GetFloatField(obj, f);
        clear_exception();
        return r;
    }

    inline double get_field_double(jobject obj, const char* cls, const char* field)
    {
        if (!obj) return 0.0;
        jclass c = safe_find_class(cls);
        if (!c) return 0.0;
        jfieldID f = g_env->GetFieldID(c, field, "D");
        if (!f) { clear_exception(); return 0.0; }
        double r = g_env->GetDoubleField(obj, f);
        clear_exception();
        return r;
    }

    inline void set_field_double(jobject obj, const char* cls,
                                  const char* field, double val)
    {
        if (!obj) return;
        jclass c = safe_find_class(cls);
        if (!c) return;
        jfieldID f = g_env->GetFieldID(c, field, "D");
        if (!f) { clear_exception(); return; }
        g_env->SetDoubleField(obj, f, val);
        clear_exception();
    }

    inline void set_field_float(jobject obj, const char* cls,
                                 const char* field, float val)
    {
        if (!obj) return;
        jclass c = safe_find_class(cls);
        if (!c) return;
        jfieldID f = g_env->GetFieldID(c, field, "F");
        if (!f) { clear_exception(); return; }
        g_env->SetFloatField(obj, f, val);
        clear_exception();
    }

    // ── OFFSET constants — rederive per Craftrise build ───────────────────
    // Run: java -jar fernflower.jar craftrise.jar out/
    // grep for: static.*Minecraft.*theMinecraft OR getInstance
    // grep for: double posX / EntityPlayer fields
    constexpr const char* CLS_MINECRAFT     = "net/minecraft/client/Minecraft";
    constexpr const char* FLD_MC_INSTANCE   = "theMinecraft";
    constexpr const char* FLD_MC_PLAYER     = "thePlayer";
    constexpr const char* CLS_ENTITY_PLAYER = "net/minecraft/entity/player/EntityPlayer";
    constexpr const char* FLD_POS_X         = "posX";
    constexpr const char* FLD_POS_Y         = "posY";
    constexpr const char* FLD_POS_Z         = "posZ";
    constexpr const char* FLD_HEALTH        = "health";
    constexpr const char* FLD_MOTION_X      = "motionX";
    constexpr const char* FLD_MOTION_Y      = "motionY";
    constexpr const char* FLD_MOTION_Z      = "motionZ";
    constexpr const char* FLD_ON_GROUND     = "onGround";
    constexpr const char* FLD_YAW           = "rotationYaw";
    constexpr const char* FLD_PITCH         = "rotationPitch";
    constexpr const char* FLD_WORLD         = "theWorld";
    constexpr const char* CLS_WORLD         = "net/minecraft/world/World";
    constexpr const char* FLD_ENTITY_LIST   = "loadedEntityList";

    struct PlayerData {
        double x, y, z;
        float  health;
        double motX, motY, motZ;
        bool   onGround;
        float  yaw, pitch;
        jobject obj;
    };

    // ── Thread-safe player cache ──────────────────────────────────────────
    // tick_cache() runs on the game/main thread (DllMain worker) every ~50ms.
    // h_Present reads g_player_cache under g_cache_mtx instead of calling JNI
    // directly — prevents deadlock when craft inventory is open and Minecraft's
    // render thread holds JVM internal monitors.

    struct CachedPlayer {
        double  x{}, y{}, z{};
        float   health{}, yaw{}, pitch{};
        double  motX{}, motY{}, motZ{};
        bool    onGround{};
        jobject obj{};        // global ref — valid across threads
        bool    valid{};
    };

    inline std::mutex     g_cache_mtx;
    inline CachedPlayer   g_player_cache{};

    inline void tick_cache()
    {
        auto pd = []() -> std::optional<PlayerData> {
            if (!g_env) return std::nullopt;

            jobject mc = get_static_obj(CLS_MINECRAFT, FLD_MC_INSTANCE,
                                        "Lnet/minecraft/client/Minecraft;");
            if (!mc) return std::nullopt;

            jobject player = get_field_obj(mc, CLS_MINECRAFT, FLD_MC_PLAYER,
                                           "Lnet/minecraft/entity/player/EntityPlayer;");
            if (!player) return std::nullopt;

            PlayerData p{};
            p.obj     = player;
            p.x       = get_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_X);
            p.y       = get_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Y);
            p.z       = get_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Z);
            p.health  = get_field_float (player, CLS_ENTITY_PLAYER, FLD_HEALTH);
            p.motX    = get_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_X);
            p.motY    = get_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Y);
            p.motZ    = get_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Z);
            p.yaw     = get_field_float (player, CLS_ENTITY_PLAYER, FLD_YAW);
            p.pitch   = get_field_float (player, CLS_ENTITY_PLAYER, FLD_PITCH);
            {
                jclass   c = safe_find_class(CLS_ENTITY_PLAYER);
                jfieldID f = c ? g_env->GetFieldID(c, FLD_ON_GROUND, "Z") : nullptr;
                if (!f) clear_exception();
                p.onGround = (f && c) ? (g_env->GetBooleanField(player, f) != 0) : false;
                clear_exception();
            }
            return p;
        }();

        std::lock_guard<std::mutex> lk(g_cache_mtx);
        if (pd) {
            g_player_cache.x        = pd->x;
            g_player_cache.y        = pd->y;
            g_player_cache.z        = pd->z;
            g_player_cache.health   = pd->health;
            g_player_cache.yaw      = pd->yaw;
            g_player_cache.pitch    = pd->pitch;
            g_player_cache.motX     = pd->motX;
            g_player_cache.motY     = pd->motY;
            g_player_cache.motZ     = pd->motZ;
            g_player_cache.onGround = pd->onGround;
            g_player_cache.obj      = pd->obj;
            g_player_cache.valid    = true;
        } else {
            g_player_cache.valid = false;
        }
    }

    // Returns a snapshot of the cached player — safe to call from any thread.
    inline std::optional<CachedPlayer> get_cached_player()
    {
        std::lock_guard<std::mutex> lk(g_cache_mtx);
        if (!g_player_cache.valid) return std::nullopt;
        return g_player_cache;
    }

    inline std::optional<PlayerData> get_local_player()
    {
        if (!g_env) return std::nullopt;

        jobject mc = get_static_obj(CLS_MINECRAFT, FLD_MC_INSTANCE,
                                    "Lnet/minecraft/client/Minecraft;");
        if (!mc) return std::nullopt;

        jobject player = get_field_obj(mc, CLS_MINECRAFT, FLD_MC_PLAYER,
                                       "Lnet/minecraft/entity/player/EntityPlayer;");
        if (!player) return std::nullopt;

        PlayerData pd{};
        pd.obj     = player;
        pd.x       = get_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_X);
        pd.y       = get_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Y);
        pd.z       = get_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Z);
        pd.health  = get_field_float (player, CLS_ENTITY_PLAYER, FLD_HEALTH);
        pd.motX    = get_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_X);
        pd.motY    = get_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Y);
        pd.motZ    = get_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Z);
        pd.yaw     = get_field_float (player, CLS_ENTITY_PLAYER, FLD_YAW);
        pd.pitch   = get_field_float (player, CLS_ENTITY_PLAYER, FLD_PITCH);

        {
            jclass  c  = safe_find_class(CLS_ENTITY_PLAYER);
            jfieldID f = c ? g_env->GetFieldID(c, FLD_ON_GROUND, "Z") : nullptr;
            if (!f) clear_exception();
            pd.onGround = (f && c) ? (g_env->GetBooleanField(player, f) != 0) : false;
            clear_exception();
        }

        return pd;
    }

    inline void set_player_pos(jobject player, double x, double y, double z)
    {
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_X, x);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Y, y);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Z, z);
    }

    inline void set_player_motion(jobject player, double mx, double my, double mz)
    {
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_X, mx);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Y, my);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Z, mz);
    }

    inline void set_player_look(jobject player, float yaw, float pitch)
    {
        set_field_float(player, CLS_ENTITY_PLAYER, FLD_YAW,   yaw);
        set_field_float(player, CLS_ENTITY_PLAYER, FLD_PITCH, pitch);
    }
}
