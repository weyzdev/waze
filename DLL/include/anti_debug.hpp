// lang: C++20, file: anti_debug.hpp, target: Windows 11 x64, MSVC
// desc: Anti-debug and anti-VM checks — silent fail, no crash
//
// NOTE: Do NOT include ntstatus.h here — windows.h (pulled in by config.hpp)
// is already compiled by the time this header is processed, so WIN32_NO_STATUS
// cannot prevent the 64+ C4005 STATUS_* macro redefinitions.
// NTSTATUS and NT_SUCCESS come from winternl.h which is safe to include after
// windows.h without redefinition conflicts.

#pragma once
#include <windows.h>
#include <intrin.h>
#include <winternl.h>

// NT_SUCCESS may not be defined if winternl.h is minimal — define it ourselves
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif

// Full PEB definition — winternl.h only exposes a partial one
typedef struct _PEB_FULL {
    BYTE Reserved1[2];
    BYTE BeingDebugged;
    BYTE Reserved2[1];
    PVOID Reserved3[2];
    PVOID Ldr;
    PVOID ProcessParameters;
    PVOID Reserved4[3];
    PVOID AtlThunkSListPtr;
    PVOID Reserved5;
    ULONG Reserved6;
    PVOID Reserved7;
    ULONG Reserved8;
    ULONG AtlThunkSListPtr32;
    PVOID Reserved9[45];
    BYTE  Reserved10[96];
    PVOID PostProcessInitRoutine;
    BYTE  Reserved11[128];
    PVOID Reserved12[1];
    ULONG SessionId;
    // NtGlobalFlag lives at 0xBC (x64)
} PEB_FULL;

// NtQueryInformationProcess typedef (not in public headers)
typedef NTSTATUS(WINAPI* pNtQIP)(HANDLE, UINT, PVOID, ULONG, PULONG);

namespace waze::evasion
{
    // Returns true if a debugger or analysis environment is detected.
    // If true: DllMain should return TRUE without loading features.
    inline bool debugger_present()
    {
        // 1. IsDebuggerPresent — basic, caught by most debuggers but
        //    still filters out script-kiddie analysts.
        if (IsDebuggerPresent()) return true;

        // 2. CheckRemoteDebuggerPresent
        BOOL remote = FALSE;
        CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote);
        if (remote) return true;

        // 3. NtQueryInformationProcess — ProcessDebugPort (7)
        //    Returns non-zero port handle if kernel debugger attached.
        //    Resolve dynamically to avoid IAT flagging.
        HMODULE ntdll = GetModuleHandleA("ntdll.dll");
        if (ntdll)
        {
            auto NtQIP = reinterpret_cast<pNtQIP>(
                             GetProcAddress(ntdll, "NtQueryInformationProcess"));
            if (NtQIP)
            {
                HANDLE dbgPort = nullptr;
                NTSTATUS st = NtQIP(GetCurrentProcess(), 7 /*ProcessDebugPort*/,
                                    &dbgPort, sizeof(dbgPort), nullptr);
                if (NT_SUCCESS(st) && dbgPort != nullptr) return true;
            }
        }

        // 4. Timing check — RDTSC delta, debugger breaks inflate timing
        {
            UINT64 t1 = __rdtsc();
            volatile int x = 0;
            for (int i = 0; i < 1000; i++) x += i;
            UINT64 t2 = __rdtsc();
            if ((t2 - t1) > 2'000'000ULL) return true;  // >~1ms on modern HW = breakpoint
        }

        // 5. Heap flags — debug heap sets flags in PEB
        {
            PEB_FULL* peb = reinterpret_cast<PEB_FULL*>(__readgsqword(0x60));
            // NtGlobalFlag at PEB+0xBC; debug heap sets 0x70
            ULONG ntgf = *reinterpret_cast<PULONG>(
                              reinterpret_cast<BYTE*>(peb) + 0xBC);
            if (ntgf & 0x70) return true;
        }

        return false;
    }
}
