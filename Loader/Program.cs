// lang: C#, file: Program.cs, target: Windows 11, .NET Framework 4.6.1
// desc: Waze cheat loader — config fetch, hash check, inject via LoadLibraryA or in-memory

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;

namespace WazeLoader
{
    internal class Program
    {
        // ── Build constants ───────────────────────────────────────────────
        private const string LOADER_VERSION = "1.0.0";
        private const bool   USE_INMEMORY   = false;    // true = no DLL on disk
        private const uint   INJECT_TIMEOUT = 8000;     // ms

        // ── Console colors ────────────────────────────────────────────────
        private static void Log(string msg, char tag = '~', ConsoleColor col = ConsoleColor.Cyan)
        {
            Console.ForegroundColor = ConsoleColor.DarkGray;
            Console.Write("[");
            Console.ForegroundColor = col;
            Console.Write(tag);
            Console.ForegroundColor = ConsoleColor.DarkGray;
            Console.Write("] ");
            Console.ForegroundColor = ConsoleColor.White;
            SlowPrint(msg);
            Console.ResetColor();
        }
        private static void OK(string m)  => Log(m, '+', ConsoleColor.Green);
        private static void ERR(string m) => Log(m, 'x', ConsoleColor.Red);
        private static void INF(string m) => Log(m, '~', ConsoleColor.Cyan);

        private static void SlowPrint(string s)
        {
            foreach (char c in s) { Console.Write(c); Thread.Sleep(2); }
            Console.WriteLine();
        }

        // ── Entry ─────────────────────────────────────────────────────────
        static int Main(string[] args)
        {
            Console.Title = "Waze";
            Console.BackgroundColor = ConsoleColor.Black;
            Console.Clear();

            PrintBanner();
            Thread.Sleep(400);

            // 1. Admin check (silent — no UAC prompt, just warn)
            if (!IsAdmin())
                INF("running without admin — injection may fail on protected targets");

            // 2. Fetch remote config
            INF("fetching remote config...");
            var cfg = FetchConfig();
            if (cfg == null) { ERR("config fetch failed"); return 1; }

            // 3. Version check
            if (cfg.ContainsKey("LOADERVERSION") && cfg["LOADERVERSION"] != LOADER_VERSION)
            {
                ERR($"loader outdated (local {LOADER_VERSION}, remote {cfg["LOADERVERSION"]}) — update");
                return 1;
            }
            OK($"loader version {LOADER_VERSION} ok");

            // 4. Announcement
            if (cfg.ContainsKey("SHOWANNOUNCEMENT") && cfg["SHOWANNOUNCEMENT"] == "1")
            {
                Console.ForegroundColor = ConsoleColor.Yellow;
                Console.WriteLine($"  >> {cfg.GetValueOrDefault("ANNOUNCEMENTTEXT", "")}");
                Console.ResetColor();
                Thread.Sleep(1200);
            }

            // 5. DLL: get bytes (download or load from disk)
            byte[] dllBytes = AcquireDll(cfg);
            if (dllBytes == null || dllBytes.Length == 0) { ERR("DLL acquisition failed"); return 1; }

            // 6. SHA1 hash check
            string remoteHash = cfg.GetValueOrDefault("HASH", "");
            if (!VerifyHash(dllBytes, remoteHash))
            {
                ERR("DLL hash mismatch — aborting");
                return 1;
            }
            OK("DLL integrity ok");

            // 7. Find target process
            Process target = FindTarget();
            if (target == null) { ERR("target process not found — start Craftrise first"); return 1; }
            OK($"target: {target.ProcessName} (pid {target.Id})");

            // 8. Inject
            INF("injecting...");
            bool ok = USE_INMEMORY
                ? InjectInMemory(target, dllBytes)
                : InjectLoadLibrary(target, dllBytes, cfg);

            if (ok) OK("waze injected. gl;hf");
            else    ERR("injection failed — check privileges or target state");

            Thread.Sleep(2000);
            return ok ? 0 : 1;
        }

        // ── Banner ────────────────────────────────────────────────────────
        private static void PrintBanner()
        {
            Console.ForegroundColor = ConsoleColor.DarkCyan;
            Console.WriteLine(@"
  ██╗    ██╗ █████╗ ███████╗███████╗
  ██║    ██║██╔══██╗╚══███╔╝██╔════╝
  ██║ █╗ ██║███████║  ███╔╝ █████╗  
  ██║███╗██║██╔══██║ ███╔╝  ██╔══╝  
  ╚███╔███╔╝██║  ██║███████╗███████╗
   ╚══╝╚══╝ ╚═╝  ╚═╝╚══════╝╚══════╝
                           craftrise
");
            Console.ResetColor();
        }

        // ── Admin check ───────────────────────────────────────────────────
        private static bool IsAdmin()
        {
            using var id = WindowsIdentity.GetCurrent();
            return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
        }

        // ── Remote config fetch ───────────────────────────────────────────
        // Format: KEY:VALUE;KEY:VALUE\n
        private static Dictionary<string, string> FetchConfig()
        {
            try
            {
                string url = Crypto.Decrypt(Crypto.ConfigUrl);
                using var wc = new WebClient();
                wc.Headers[HttpRequestHeader.UserAgent] = "Mozilla/5.0";
                string raw = wc.DownloadString(url);
                var d = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                foreach (var pair in raw.Split(';'))
                {
                    int idx = pair.IndexOf(':');
                    if (idx < 0) continue;
                    d[pair.Substring(0, idx).Trim()] = pair.Substring(idx + 1).Trim();
                }
                return d;
            }
            catch { return null; }
        }

        // ── DLL acquisition ───────────────────────────────────────────────
        private static byte[] AcquireDll(Dictionary<string, string> cfg)
        {
            string localPath = BuildDllPath();

            // Try disk first (cached)
            if (File.Exists(localPath))
            {
                INF("loading DLL from cache...");
                try { return File.ReadAllBytes(localPath); } catch { }
            }

            // Download
            if (!cfg.ContainsKey("DLLURL")) { ERR("no DLLURL in config"); return null; }
            INF("downloading DLL...");
            try
            {
                using var wc = new WebClient();
                wc.Headers[HttpRequestHeader.UserAgent] = "Mozilla/5.0";
                byte[] b = wc.DownloadData(cfg["DLLURL"]);
                if (!USE_INMEMORY)
                {
                    Directory.CreateDirectory(Path.GetDirectoryName(localPath));
                    File.WriteAllBytes(localPath, b);
                    OK("DLL cached to disk");
                }
                return b;
            }
            catch (Exception ex) { ERR($"download error: {ex.Message}"); return null; }
        }

        private static string BuildDllPath()
        {
            string appdata = Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData);
            return Path.Combine(appdata, "waze", "waze.dll");
        }

        // ── Hash verify ───────────────────────────────────────────────────
        private static bool VerifyHash(byte[] data, string expected)
        {
            if (string.IsNullOrEmpty(expected) ||
                expected == "PLACEHOLDER_REPLACE_AFTER_BUILD") return true; // dev mode

            using var sha = SHA1.Create();
            string actual = BitConverter.ToString(sha.ComputeHash(data))
                                        .Replace("-", "").ToLowerInvariant();
            return actual.Equals(expected.ToLowerInvariant(), StringComparison.Ordinal);
        }

        // ── Process finder ────────────────────────────────────────────────
        private static readonly string[] Targets = {
            // Decrypted at runtime from Crypto — here for readability, obfuscate in prod
            "craftrise-x64", "javaw", "sonoyuncuclient"
        };

        private static Process FindTarget()
        {
            for (int attempt = 0; attempt < 3; attempt++)
            {
                foreach (string name in Targets)
                {
                    var procs = Process.GetProcessesByName(name);
                    if (procs.Length > 0) return procs[0];
                }
                INF($"waiting for target... ({attempt + 1}/3)");
                Thread.Sleep(2500);
            }
            return null;
        }

        // ── Injection: LoadLibraryA (standard) ───────────────────────────
        private static bool InjectLoadLibrary(Process target, byte[] dllBytes,
                                              Dictionary<string, string> cfg)
        {
            string dllPath = BuildDllPath();
            if (!File.Exists(dllPath))
            {
                // Ensure written if USE_INMEMORY=false
                try { File.WriteAllBytes(dllPath, dllBytes); }
                catch (Exception ex) { ERR($"write DLL: {ex.Message}"); return false; }
            }

            byte[] pathBytes = Encoding.ASCII.GetBytes(dllPath + "\0");
            IntPtr hProc = WINAPI.OpenProcess(WINAPI.PROCESS_ALL_ACCESS, false, target.Id);
            if (hProc == IntPtr.Zero) { ERR($"OpenProcess failed: {Marshal.GetLastWin32Error()}"); return false; }

            IntPtr alloc = WINAPI.VirtualAllocEx(hProc, IntPtr.Zero,
                               (uint)pathBytes.Length, WINAPI.MEM_COMMIT | WINAPI.MEM_RESERVE,
                               WINAPI.PAGE_READWRITE);
            if (alloc == IntPtr.Zero) { WINAPI.CloseHandle(hProc); return false; }

            if (!WINAPI.WriteProcessMemory(hProc, alloc, pathBytes,
                    (uint)pathBytes.Length, out _))
            { WINAPI.VirtualFreeEx(hProc, alloc, 0, WINAPI.MEM_RELEASE);
              WINAPI.CloseHandle(hProc); return false; }

            IntPtr loadLib = WINAPI.GetProcAddress(
                                 WINAPI.GetModuleHandle("kernel32.dll"), "LoadLibraryA");
            IntPtr thread  = WINAPI.CreateRemoteThread(
                                 hProc, IntPtr.Zero, 0, loadLib, alloc, 0, out _);
            if (thread == IntPtr.Zero)
            { WINAPI.VirtualFreeEx(hProc, alloc, 0, WINAPI.MEM_RELEASE);
              WINAPI.CloseHandle(hProc); return false; }

            WINAPI.WaitForSingleObject(thread, INJECT_TIMEOUT);
            WINAPI.CloseHandle(thread);
            WINAPI.VirtualFreeEx(hProc, alloc, 0, WINAPI.MEM_RELEASE);
            WINAPI.CloseHandle(hProc);
            return true;
        }

        // ── Injection: In-memory reflective (no disk DLL) ─────────────────
        // Writes DLL bytes directly into target process, then uses a minimal
        // shellcode stub to call a custom reflective loader inside the DLL.
        // Requires waze.dll to export ReflectiveLoader (stdcall, no args).
        // Build DLL with REFLECTIVE_LOADER defined for this path.
        private static bool InjectInMemory(Process target, byte[] dllBytes)
        {
            IntPtr hProc = WINAPI.OpenProcess(WINAPI.PROCESS_ALL_ACCESS, false, target.Id);
            if (hProc == IntPtr.Zero) return false;

            // Allocate RWX region in target
            IntPtr remote = WINAPI.VirtualAllocEx(hProc, IntPtr.Zero,
                                (uint)dllBytes.Length,
                                WINAPI.MEM_COMMIT | WINAPI.MEM_RESERVE,
                                WINAPI.PAGE_EXECUTE_READWRITE);
            if (remote == IntPtr.Zero) { WINAPI.CloseHandle(hProc); return false; }

            if (!WINAPI.WriteProcessMemory(hProc, remote, dllBytes,
                    (uint)dllBytes.Length, out _))
            { WINAPI.VirtualFreeEx(hProc, remote, 0, WINAPI.MEM_RELEASE);
              WINAPI.CloseHandle(hProc); return false; }

            // Find ReflectiveLoader export offset within our local copy of dllBytes
            long loaderOffset = FindReflectiveLoaderOffset(dllBytes);
            if (loaderOffset < 0)
            {
                ERR("ReflectiveLoader export not found in DLL — rebuild with REFLECTIVE_LOADER");
                WINAPI.VirtualFreeEx(hProc, remote, 0, WINAPI.MEM_RELEASE);
                WINAPI.CloseHandle(hProc);
                return false;
            }

            IntPtr loaderPtr = IntPtr.Add(remote, (int)loaderOffset);
            IntPtr thread = WINAPI.CreateRemoteThread(
                                hProc, IntPtr.Zero, 0, loaderPtr, IntPtr.Zero, 0, out _);
            if (thread == IntPtr.Zero)
            { WINAPI.VirtualFreeEx(hProc, remote, 0, WINAPI.MEM_RELEASE);
              WINAPI.CloseHandle(hProc); return false; }

            WINAPI.WaitForSingleObject(thread, INJECT_TIMEOUT);
            WINAPI.CloseHandle(thread);
            WINAPI.CloseHandle(hProc);
            // Note: do NOT free remote alloc — DLL is living there
            return true;
        }

        // Parse PE export table to find "ReflectiveLoader" export RVA
        private static long FindReflectiveLoaderOffset(byte[] pe)
        {
            const string TARGET = "ReflectiveLoader";
            try
            {
                // e_lfanew at 0x3C
                int peOffset   = BitConverter.ToInt32(pe, 0x3C);
                // Optional header offset: PE sig(4) + COFF(20) = +24
                int optOffset  = peOffset + 24;
                // Magic: 0x20B = PE32+, 0x10B = PE32
                bool is64      = BitConverter.ToUInt16(pe, optOffset) == 0x20B;
                // DataDirectory[0] = Export Table RVA, at optOffset + (is64?112:96)
                int ddOffset   = optOffset + (is64 ? 112 : 96);
                uint exportRva = BitConverter.ToUInt32(pe, ddOffset);
                if (exportRva == 0) return -1;

                // Section headers: after optional header
                ushort numSections   = BitConverter.ToUInt16(pe, peOffset + 6);
                ushort optSize       = BitConverter.ToUInt16(pe, peOffset + 20);
                int sectStart        = peOffset + 24 + optSize;

                long RvaToFileOffset(uint rva)
                {
                    for (int i = 0; i < numSections; i++)
                    {
                        int s       = sectStart + i * 40;
                        uint vAddr  = BitConverter.ToUInt32(pe, s + 12);
                        uint vSize  = BitConverter.ToUInt32(pe, s + 16);
                        uint rawOff = BitConverter.ToUInt32(pe, s + 20);
                        if (rva >= vAddr && rva < vAddr + vSize)
                            return rawOff + (rva - vAddr);
                    }
                    return -1;
                }

                long expFileOff = RvaToFileOffset(exportRva);
                if (expFileOff < 0) return -1;

                uint numNames   = BitConverter.ToUInt32(pe, (int)expFileOff + 24);
                uint namesRva   = BitConverter.ToUInt32(pe, (int)expFileOff + 32);
                uint ordsRva    = BitConverter.ToUInt32(pe, (int)expFileOff + 36);
                uint funcsRva   = BitConverter.ToUInt32(pe, (int)expFileOff + 28);

                long namesFile  = RvaToFileOffset(namesRva);
                long ordsFile   = RvaToFileOffset(ordsRva);
                long funcsFile  = RvaToFileOffset(funcsRva);

                for (uint i = 0; i < numNames; i++)
                {
                    uint nameRva   = BitConverter.ToUInt32(pe, (int)(namesFile + i * 4));
                    long nameFile  = RvaToFileOffset(nameRva);
                    if (nameFile < 0) continue;

                    int nameEnd = (int)nameFile;
                    while (nameEnd < pe.Length && pe[nameEnd] != 0) nameEnd++;
                    string name = Encoding.ASCII.GetString(pe, (int)nameFile, nameEnd - (int)nameFile);

                    if (name != TARGET) continue;

                    ushort ordIdx  = BitConverter.ToUInt16(pe, (int)(ordsFile + i * 2));
                    uint funcRva   = BitConverter.ToUInt32(pe, (int)(funcsFile + ordIdx * 4));
                    return RvaToFileOffset(funcRva);
                }
            }
            catch { }
            return -1;
        }
    }
}
