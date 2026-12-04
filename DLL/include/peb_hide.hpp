// lang: C++17, file: peb_hide.hpp, target: Windows 11 x64, MSVC
// desc: Unlink waze.dll from all three PEB Ldr lists to hide from EnumProcessModules

#pragma once
#include <windows.h>
#include <winternl.h>

namespace waze::evasion
{
    // LIST_ENTRY unlink helper
    inline void unlink_entry(LIST_ENTRY* entry)
    {
        entry->Blink->Flink = entry->Flink;
        entry->Flink->Blink = entry->Blink;
        entry->Flink = entry->Blink = entry;  // point to self — avoids null deref
    }

    // Hide the module whose DllBase matches our own from all three PEB Ldr lists.
    // Call once from DllMain after all init — do not call before imports are resolved.
    inline void hide_from_peb()
    {
        // Get PEB via TEB
        PPEB peb = reinterpret_cast<PPEB>(__readgsqword(0x60));
        PPEB_LDR_DATA ldr = peb->Ldr;

        // Our own base address
        const PVOID own_base = reinterpret_cast<PVOID>(
            reinterpret_cast<HMODULE>(
                &__ImageBase  // linker symbol: our module base
            )
        );

        // Walk InLoadOrderModuleList
        {
            auto head  = &ldr->InLoadOrderModuleList;
            auto entry = head->Flink;
            while (entry != head)
            {
                auto mod = CONTAINING_RECORD(entry, LDR_DATA_TABLE_ENTRY, InLoadOrderLinks);
                auto next = entry->Flink;
                if (mod->DllBase == own_base)
                {
                    unlink_entry(&mod->InLoadOrderLinks);
                    unlink_entry(&mod->InMemoryOrderLinks);
                    unlink_entry(&mod->InInitializationOrderLinks);
                    // Zero the base so a lingering pointer doesn't reveal us
                    mod->DllBase = nullptr;
                    break;
                }
                entry = next;
            }
        }
    }
}

// Linker symbol for our own image base
extern "C" IMAGE_DOS_HEADER __ImageBase;
