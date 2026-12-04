# Waze — Build Guide

## Proje Yapısı

```
waze/
├── Loader/
│   ├── Program.cs          — main entry, inject logic, in-memory seçeneği
│   ├── WINAPI.cs           — P/Invoke wrappers
│   ├── Crypto.cs           — XOR string obfuscation
│   └── Waze.Loader.csproj
│
├── DLL/
│   ├── include/
│   │   ├── anti_debug.hpp  — IsDebuggerPresent, RDTSC, heap flags
│   │   ├── peb_hide.hpp    — PEB Ldr unlink (3 listeden çıkar)
│   │   ├── config.hpp      — tüm feature ayarları, global RNG
│   │   ├── rotation.hpp    — silent rot + smooth rot
│   │   ├── jvm_bridge.hpp  — JNI attach, field read/write
│   │   ├── killaura.hpp    — killaura + velocity reduction
│   │   ├── autoclicker.hpp — autoclicker + lcmacro
│   │   ├── scaffold.hpp    — silent scaffold
│   │   ├── movement.hpp    — speed / fly / tpaura
│   │   ├── esp.hpp         — PlayerESP + nametags, world2screen
│   │   └── dx_hook.hpp     — Present hook, HUD, WndProc
│   ├── src/
│   │   └── dllmain.cpp     — DllMain, thread spawn
│   └── waze.vcxproj
│
└── BUILD.md
```

---

## DLL Build (MSVC 2022)

### 1. Bağımlılıklar

**ImGui** (kaynak dosya olarak — DLL build içine gömülür):
```
git clone https://github.com/ocornut/imgui vendor/imgui
```
`vendor/imgui/backends/` içinden sadece:
- `imgui_impl_dx11.cpp / .h`
- `imgui_impl_win32.cpp / .h`

**JDK** (jni.h için):
```
C:\Program Files\Java\jdk-21\include\
C:\Program Files\Java\jdk-21\include\win32\
```
Craftrise hangi JDK'yı kullanıyorsa (`craftrise\runtime\include\`) onu kullan — JNI ABI uyumlu olmak zorunda.

### 2. Visual Studio ayarları

`waze.vcxproj` dosyasını VS 2022'de aç.
Proje Özellikleri → C/C++ → Additional Include Directories:
```
include
vendor\imgui
vendor\imgui\backends
C:\Program Files\Java\jdk-21\include
C:\Program Files\Java\jdk-21\include\win32
```

Linker → Additional Dependencies (zaten vcxproj'ta var):
```
d3d11.lib dxgi.lib kernel32.lib user32.lib
```

Runtime Library: **Multi-threaded (/MT)** — VCRUNTIME bağımlılığı yok.

### 3. Derleme

```
msbuild waze.vcxproj /p:Configuration=Release /p:Platform=x64
```

veya VS GUI: Release | x64 → Build.

Çıktı: `bin\Release\waze.dll`

---

## Loader Build (.NET 4.6.1)

VS'de `Waze.Loader.csproj` aç → Release | AnyCPU → Build.

**Crypto.cs'yi güncelle** — derlemeden önce:
1. `Crypto.Encrypt("your_config_url")` çalıştır (offline), byte array'ini `ConfigUrl`'e yaz.
2. `Crypto.Encrypt("your_dll_url")` → config dosyasında `DLLURL` field'ı.
3. DLL build tamamlanınca SHA1'i hesapla:
   ```powershell
   (Get-FileHash .\waze.dll -Algorithm SHA1).Hash
   ```
   `Crypto.ExpectedSha1`'e yaz.

---

## OFFSET Derivasyonu

Craftrise update sonrası her seferinde:

1. **Cheat Engine** ile `craftrise-x64.exe`'ye attach.
2. `jvm.dll` modülünü bul → `JNI_GetCreatedJavaVMs` export kontrol.
3. **fernflower** veya **CFR** ile Craftrise JAR'ı decompile:
   ```
   java -jar fernflower.jar craftrise\game\client.jar decompiled\
   ```
4. `posX`, `posY`, `posZ` field'larını grep'le:
   ```
   grep -r "posX" decompiled\ --include="*.java" -l
   ```
5. Bulunan class path'ini `jvm_bridge.hpp` içindeki `CLS_ENTITY_PLAYER`,
   `FLD_POS_X` vb. constant'larına yaz.
6. Aynı şekilde: `swingItem`, `attackEntity`, `rightClickMouse`,
   `PlayerControllerMP`, `loadedEntityList`, `thePlayer`, `theWorld`.

Obfuscated isimler per-build değişir. Her update sonrası rederive et.

---

## Çalıştırma

1. Craftrise'ı başlat, oyuna gir.
2. `Waze.exe`'yi admin olarak çalıştır (ya da ProcessHacker ile aynı integrity seviyesinde).
3. Inject başarılı → oyun içi INSERT ile HUD aç.
4. HOME = panik: tüm feature'lar devre dışı, hooklar kaldırılır.

---

## Notlar

- **vftable hook**: DX11 Present'i vftable patch ile hookluyoruz (minhook yok).
  Eğer anticheat integrity scan yaparsa, hook byte'larını scan penceresi öncesi restore et,
  sonra tekrar patch'le. `dx_hook.hpp`'ta bu mantığı ekle gerekirse.

- **PEB hide**: `evasion::hide_from_peb()` DllMain'de çağrılıyor. `EnumProcessModules`
  artık waze.dll'i görmez. Craftrise'ın kendi modül taraması da onu görmez.

- **JNI field isimlerinin tamamı OFFSET** — Craftrise her build'de Proguard ile obfuscate eder.
  `BUILD.md`'deki offset derivasyon adımlarını her güncellemeden sonra uygula.

- **In-memory inject** (USE_INMEMORY=true): Loader disk'e DLL yazmaz,
  doğrudan hedef process'e yazar. `ReflectiveLoader` export'u waze.dll'de tanımlı
  olmalı — ek kaynak: https://github.com/stephenfewer/ReflectiveDLLInjection
