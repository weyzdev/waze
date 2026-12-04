// lang: C++17, file: jvm_bridge.hpp, target: Windows 11 x64, MSVC
// desc: JVM bridge via JNI — attaches to running JVM, reflects Minecraft fields
// OFFSET: all field names are obfuscated per Craftrise build — rederive with:
//   java -cp craftrise.jar -Xms1g net.minecraft.client.main.Main
//   then fernflower/CFR decompile + match field names.

#pragma once
#include <windows.h>
#include <jni.h>      // from JDK include — add to VS include path
#include <string>
#include <optional>
#include <vector>

// jni.h path: C:\Program Files\Java\jdk-21\include\win32\jni_md.h
// Add to VS: Project > Properties > C/C++ > Additional Include Directories

typedef jint(JNICALL* pJNI_GetCreatedJavaVMs)(JavaVM**, jsize, jsize*);

namespace waze::jvm
{
    inline JavaVM*  g_jvm    = nullptr;
    inline JNIEnv*  g_env    = nullptr;
    inline HMODULE  g_jvmdll = nullptr;

    // ── Init: attach to running JVM ───────────────────────────────────────
    // Returns true on success. Call once from worker thread.
    inline bool init()
    {
        g_jvmdll = GetModuleHandleA("jvm.dll");
        if (!g_jvmdll) return false;  // native client, not JVM

        auto fn = reinterpret_cast<pJNI_GetCreatedJavaVMs>(
                      GetProcAddress(g_jvmdll, "JNI_GetCreatedJavaVMs"));
        if (!fn) return false;

        JavaVM* vms[1] = {};
        jsize count    = 0;
        if (fn(vms, 1, &count) != JNI_OK || count == 0) return false;

        g_jvm = vms[0];

        // Attach current native thread to JVM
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

    // ── Helper: get static field from class ──────────────────────────────
    inline jobject get_static_obj(const char* cls, const char* field, const char* sig)
    {
        jclass c = g_env->FindClass(cls);
        if (!c) return nullptr;
        jfieldID f = g_env->GetStaticFieldID(c, field, sig);
        if (!f) return nullptr;
        return g_env->GetStaticObjectField(c, f);
    }

    inline jobject get_field_obj(jobject obj, const char* cls,
                                  const char* field, const char* sig)
    {
        jclass c = g_env->FindClass(cls);
        if (!c) return nullptr;
        jfieldID f = g_env->GetFieldID(c, field, sig);
        if (!f) return nullptr;
        return g_env->GetObjectField(obj, f);
    }

    inline float get_field_float(jobject obj, const char* cls, const char* field)
    {
        jclass c   = g_env->FindClass(cls);
        if (!c) return 0.f;
        jfieldID f = g_env->GetFieldID(c, field, "F");
        if (!f) return 0.f;
        return g_env->GetFloatField(obj, f);
    }

    inline double get_field_double(jobject obj, const char* cls, const char* field)
    {
        jclass c   = g_env->FindClass(cls);
        if (!c) return 0.0;
        jfieldID f = g_env->GetFieldID(c, field, "D");
        if (!f) return 0.0;
        return g_env->GetDoubleField(obj, f);
    }

    inline void set_field_double(jobject obj, const char* cls,
                                  const char* field, double val)
    {
        jclass c   = g_env->FindClass(cls);
        if (!c) return;
        jfieldID f = g_env->GetFieldID(c, field, "D");
        if (f) g_env->SetDoubleField(obj, f, val);
    }

    inline void set_field_float(jobject obj, const char* cls,
                                 const char* field, float val)
    {
        jclass c   = g_env->FindClass(cls);
        if (!c) return;
        jfieldID f = g_env->GetFieldID(c, field, "F");
        if (f) g_env->SetFloatField(obj, f, val);
    }

    // ── Minecraft-specific accessors ──────────────────────────────────────
    // ALL class/field names below are OBFUSCATED — rederive per Craftrise build.
    // Format: "net/minecraft/obf/ClassName"
    // Use: fernflower + grep for position fields (double posX/posY/posZ pattern)

    // OFFSET — rederive: Minecraft.thePlayer field name changes per version
    constexpr const char* CLS_MINECRAFT     = "net/minecraft/client/Minecraft";
    constexpr const char* FLD_MC_INSTANCE   = "theMinecraft";   // OFFSET
    constexpr const char* FLD_MC_PLAYER     = "thePlayer";      // OFFSET
    constexpr const char* CLS_ENTITY_PLAYER = "net/minecraft/entity/player/EntityPlayer";
    constexpr const char* FLD_POS_X         = "posX";           // OFFSET — double
    constexpr const char* FLD_POS_Y         = "posY";           // OFFSET — double
    constexpr const char* FLD_POS_Z         = "posZ";           // OFFSET — double
    constexpr const char* FLD_HEALTH        = "health";         // OFFSET — float
    constexpr const char* FLD_MOTION_X      = "motionX";        // OFFSET — double
    constexpr const char* FLD_MOTION_Y      = "motionY";        // OFFSET — double
    constexpr const char* FLD_MOTION_Z      = "motionZ";        // OFFSET — double
    constexpr const char* FLD_ON_GROUND     = "onGround";       // OFFSET — boolean
    constexpr const char* FLD_YAW           = "rotationYaw";    // OFFSET — float
    constexpr const char* FLD_PITCH         = "rotationPitch";  // OFFSET — float
    constexpr const char* FLD_WORLD         = "theWorld";       // OFFSET
    constexpr const char* CLS_WORLD         = "net/minecraft/world/World";
    constexpr const char* FLD_ENTITY_LIST   = "loadedEntityList"; // OFFSET — List<Entity>

    struct PlayerData {
        double x, y, z;
        float  health;
        double motX, motY, motZ;
        bool   onGround;
        float  yaw, pitch;
        jobject obj;   // keep JNI reference for writes
    };

    inline std::optional<PlayerData> get_local_player()
    {
        if (!g_env) return std::nullopt;

        jobject mc = get_static_obj(CLS_MINECRAFT, FLD_MC_INSTANCE,
                                    "Lnet/minecraft/client/Minecraft;");
        if (!mc) return std::nullopt;

        jobject player = get_field_obj(mc, CLS_MINECRAFT, FLD_MC_PLAYER,
                                       "Lnet/minecraft/entity/player/EntityPlayer;");
        if (!player) return std::nullopt;

        PlayerData pd;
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

        // onGround — boolean field
        {
            jclass  c = g_env->FindClass(CLS_ENTITY_PLAYER);
            jfieldID f = c ? g_env->GetFieldID(c, FLD_ON_GROUND, "Z") : nullptr;
            pd.onGround = (f && g_env->GetBooleanField(player, f));
        }

        return pd;
    }

    // Write player position (for TPAura spoofed movement)
    inline void set_player_pos(jobject player, double x, double y, double z)
    {
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_X, x);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Y, y);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_POS_Z, z);
    }

    // Write motion (for velocity reduction on KillAura)
    inline void set_player_motion(jobject player, double mx, double my, double mz)
    {
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_X, mx);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Y, my);
        set_field_double(player, CLS_ENTITY_PLAYER, FLD_MOTION_Z, mz);
    }

    // Set yaw/pitch (for smooth rotation visual application)
    inline void set_player_look(jobject player, float yaw, float pitch)
    {
        set_field_float(player, CLS_ENTITY_PLAYER, FLD_YAW,   yaw);
        set_field_float(player, CLS_ENTITY_PLAYER, FLD_PITCH, pitch);
    }
}
