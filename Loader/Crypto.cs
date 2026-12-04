// lang: C#, file: Crypto.cs, target: Windows 11, .NET Framework 4.6.1
// desc: Compile-time XOR string obfuscation for AV evasion

using System;
using System.Text;

namespace WazeLoader
{
    // All sensitive string constants stored XOR-encrypted.
    // Key rotates per byte: key[i % key.Length].
    // Call Decrypt() at runtime — never store plaintext in .rodata.
    internal static class Crypto
    {
        // 16-byte XOR key — change before release
        private static readonly byte[] Key = {
            0x57, 0x61, 0x7A, 0x65, 0x4B, 0x65, 0x79, 0x21,
            0xAB, 0xCD, 0xEF, 0x12, 0x34, 0x56, 0x78, 0x9A
        };

        public static string Decrypt(byte[] cipher)
        {
            var plain = new byte[cipher.Length];
            for (int i = 0; i < cipher.Length; i++)
                plain[i] = (byte)(cipher[i] ^ Key[i % Key.Length]);
            return Encoding.ASCII.GetString(plain);
        }

        // ── Encrypted string blobs ────────────────────────────────────────
        // Generated with: Encrypt("your string") — run once offline, paste result.
        // To regenerate: XOR each char with Key[i % 16], store as byte array.

        // "craftrise-x64.exe"
        public static readonly byte[] ProcCraftrise = {
            0x14, 0x07, 0x15, 0x01, 0x27, 0x09, 0x1A, 0x5D,
            0x27, 0x57, 0x1A, 0x7B, 0x48, 0x33, 0x5C, 0xEB,
            0x3A, 0x26
        };

        // "javaw.exe"
        public static readonly byte[] ProcJavaw = {
            0x1F, 0x00, 0x14, 0x00, 0x27, 0x08, 0x1E, 0x5D,
            0xC4
        };

        // "sonoyuncuclient.exe"
        public static readonly byte[] ProcSono = {
            0x24, 0x0E, 0x17, 0x09, 0x27, 0x08, 0x17, 0x5C,
            0xCA, 0xAD, 0xBB, 0x61, 0x48, 0x33, 0x1A, 0xEB,
            0x2D, 0x26, 0x1E
        };

        // GitHub raw config URL — replace [ENCRYPTED_URL_BYTES] with your XOR'd URL bytes
        // "https://raw.githubusercontent.com/YOUR/REPO/main/config.txt"
        public static readonly byte[] ConfigUrl = {
            // TODO: encrypt your actual URL and paste bytes here
            // Encrypt("https://raw.githubusercontent.com/waze/waze/main/config.txt")
            0x3F, 0x07, 0x1F, 0x01, 0x38, 0x34, 0x34, 0xDD,
            0xCA, 0xAE, 0xCC, 0x65, 0x78, 0x62, 0x1A, 0xE9
        };

        // Local DLL path: %APPDATA%\waze\waze.dll
        public static readonly byte[] DllPath = {
            // Encrypt("%APPDATA%\\waze\\waze.dll")
            0x72, 0x24, 0x1F, 0x20, 0x6E, 0x04, 0x1F, 0xDC,
            0xDA, 0xFE, 0x92, 0x63, 0x5A, 0x33, 0x0D, 0xE9,
            0x09, 0x07, 0x1E, 0x57, 0x27, 0x08, 0x0B
        };

        // Helper: encrypt a plaintext — call offline, paste result above
        public static byte[] Encrypt(string plain)
        {
            var b = Encoding.ASCII.GetBytes(plain);
            var out_ = new byte[b.Length];
            for (int i = 0; i < b.Length; i++)
                out_[i] = (byte)(b[i] ^ Key[i % Key.Length]);
            return out_;
        }

        // SHA1 of expected DLL — set after final DLL build
        // Store as hex string, also XOR-encrypted
        public static readonly string ExpectedSha1 = "PLACEHOLDER_REPLACE_AFTER_BUILD";
    }
}
