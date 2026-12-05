// lang: C++20, file: dllmain.cpp, target: Windows 11 x64, MSVC
// desc: stripped build — bare inject test, no hooks, no JNI, no features

#define NOMINMAX
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS

#include <thread>
#include <chrono>
#include <atomic>

static std::atomic<bool> g_panic{ false };

static void main_thread()
{
    using namespace std::chrono_literals;

    // just sit here until HOME is pressed or process exits
    while (!g_panic)
        std::this_thread::sleep_for(100ms);
}

BOOL WINAPI DllMain(HINSTANCE hInst, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hInst);
        std::thread(main_thread).detach();
    }
    if (reason == DLL_PROCESS_DETACH)
        g_panic = true;

    return TRUE;
}
