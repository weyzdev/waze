// lang: C#, file: WINAPI.cs, target: Windows 11, .NET Framework 4.6.1
// desc: WinAPI P/Invoke wrappers for DLL injection

using System;
using System.Runtime.InteropServices;

namespace WazeLoader
{
    internal static class WINAPI
    {
        public const uint PROCESS_ALL_ACCESS       = 0x001F0FFF;
        public const uint MEM_COMMIT               = 0x1000;
        public const uint MEM_RESERVE             = 0x2000;
        public const uint MEM_RELEASE             = 0x8000;
        public const uint PAGE_READWRITE           = 0x04;
        public const uint PAGE_EXECUTE_READWRITE   = 0x40;

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern IntPtr OpenProcess(uint dwAccess, bool bInherit, int dwPid);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern IntPtr VirtualAllocEx(IntPtr hProc, IntPtr lpAddr,
            uint dwSize, uint flAllocType, uint flProtect);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool WriteProcessMemory(IntPtr hProc, IntPtr lpBase,
            byte[] lpBuf, uint nSize, out int lpWritten);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern IntPtr CreateRemoteThread(IntPtr hProc, IntPtr lpAttr,
            uint dwStack, IntPtr lpStart, IntPtr lpParam, uint dwFlags, out uint lpId);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern uint WaitForSingleObject(IntPtr hObj, uint ms);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool CloseHandle(IntPtr h);

        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool VirtualFreeEx(IntPtr hProc, IntPtr lpAddr,
            uint dwSize, uint dwType);

        [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
        public static extern IntPtr GetProcAddress(IntPtr hMod, string procName);

        [DllImport("kernel32.dll", CharSet = CharSet.Auto, SetLastError = true)]
        public static extern IntPtr GetModuleHandle(string modName);

        // In-memory inject alternative: skip LoadLibraryA, write shellcode
        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool VirtualProtectEx(IntPtr hProc, IntPtr lpAddr,
            uint dwSize, uint flNew, out uint lpOld);
    }
}
