# HyperNoHalo

Universal in-memory Zygisk / HyOS module that removes Xiaomi HyperOS fake "liquid glass" halo/bloom rim strokes and directional icon edge highlights **while preserving blur, tint, and transparency**.

Unlike offset-hardcoded patches, **HyperNoHalo** ships **zero firmware-specific offsets**: it dynamically resolves `libhyper_os_flutter.so` symbols from the device's own embedded `.gnu_debugdata` (XZ/LZMA2) section, verifies instruction/ABI contracts, and caches the result keyed by ELF Build-ID so OTA updates recover automatically on the next boot.

> **No system files are modified.** All hooks are applied purely in memory.

---

## Features

- **Cross-update & cross-device**: Dynamically parses `.gnu_debugdata` via bundled public-domain [xz-embedded](https://github.com/tukaani-project/xz-embedded) and caches RVAs per ELF Build-ID (`offsets.bin`). Cache hits take a few milliseconds on boot.
- **Two-layer coverage**:
  - **HWUI layer** (`zygote64` — SystemUI, Settings, third-party Android apps, and pre-`hyos_spawner` launchers) via standard **Zygisk API v4** (`hookJniNativeMethods`).
  - **HyOS Flutter layer** (`hyos_spawner` — `com.miui.home` on HyperOS 4+) via **Zygisk Next 1.5.3+ `ZN_RUNTIME_HYOS` API v1** (`inlineHook`).
- **Keeps blur intact**: Disables bloom stroke overlays and directional/reflection rim lighting instead of disabling Gaussian/Kawase blur.
- **Per-hook ABI safety guards**: Validates `Build-ID`, prologue words, function size, and calling-convention invariants (e.g., confirming `GenerateBloomStrokeTexture` clears its `std::shared_ptr<Texture>` out-param via `x0` and `getIconLight` has no PC-relative instructions in its trampoline slot). Incompatible hooks fail closed without crashing the launcher.
- **Zero-dependency resolver**: `bin/resolve_flutter` is statically linked for `arm64-v8a` and does not rely on device `xz`/`busybox`.
- **Optional config toggles**: Enable/disable individual layers without rebuilding.

---

## How It Works

### 1. HWUI Layer (`android/graphics/RenderNode`)

Intercepted by JNI class, method name, and signature (no offsets required):

| Method | Signature | Behavior |
|---|---|---|
| `nSetMiBloomStroke` | `(J[F)Z` | Returns `JNI_FALSE` |
| `nSetGlassBloom` | `(J[F)Z` | Returns `JNI_FALSE` |
| `nSetMiGlass` | `(J[F)Z` | Copies the float array (guarded `30 <= len <= 64`) and zeroes `[24]` (`uReflectionStrength`), `[28]` (`uDirectionalLightIntensity`), and `[29]` (`uDirectionalLightOppositeIntensity`). Blur, tint, saturation, and alpha are preserved. |

### 2. HyOS Flutter Layer (`libhyper_os_flutter.so`)

On install and during `post-fs-data.sh` (only when the ELF Build-ID changes), `resolve_flutter` extracts `.gnu_debugdata`, matches these 6 symbols, runs ABI checks, and atomically writes `cache/offsets.bin`:

| Target Symbol | Behavior |
|---|---|
| `Canvas::drawBloomStroke` (FFI) | No-op |
| `DlDispatcherBase::drawBloomStroke` | No-op |
| `MIHyperMaterialProcessor::RenderBloomOverlay` | Returns `true` (`1`) to skip the rim overlay while keeping the blur pass |
| `MiRenderHelper::GenerateBloomStrokeTexture` | Writes empty `std::shared_ptr<Texture>` (`stp xzr, xzr, [x0]; ret`) to remove `TextureContents::RenderImage` icon/surface bloom strokes |
| `PlatformConfigurationNativeApi::SetIconLight` (FFI) | Forwards `0` |
| `SurfaceContextVK::getIconLight` / `SurfaceContextGLES::getIconLight` | Returns `0` |

### Verified Reference Result

Tested on Xiaomi 17 Pro Max (`popsicle`, HyperOS `OS4.0.10.0.XPBCNXM`, Android 17, `libhyper_os_flutter.so` Build-ID `ce1868383434083edd372df2179d20e751c40724`):

- All **6/6** Flutter hooks resolved cleanly by `resolve_flutter` with matching RVAs and ABI guards.
- Control Center, notification cards, app drawer pills/search bar, desktop folders, and circular icons show flat frosted blur without white/gray edge halos (e.g., pure `#000000` top/bottom/left/right icon edges on dark circular icons such as Termux instead of `(60,60,60)` top / `(38,38,38)` bottom rim pixels).

---

## Requirements

- **Architecture**: `arm64-v8a`
- **Root manager**: KernelSU, Magisk, or APatch
- **Zygisk implementation**:
  - **HyperOS 4+** (`hyos_spawner`): **Zygisk Next 1.5.3+** is required for `ZN_RUNTIME_HYOS` (`com.miui.home` Flutter hooks).
  - **HyperOS 1/2/3** (`zygote64`): Any standard Zygisk API v4 provider works for HWUI hooks.

---

## Installation

1. Download the latest `HyperNoHalo-*.zip` from **Releases** (or build it yourself below).
2. Flash the zip in KernelSU / Magisk / APatch.
   - The installer automatically runs `resolve_flutter` once against `/system_ext/lib64/libhyper_os_flutter.so` and prints each hook status.
3. Perform a **soft reboot** (e.g. `ksud soft-reboot`) or full reboot.
4. Optionally tap **Action** in your root manager to inspect device info, Build-ID, and live symbol resolution status.

### After a HyperOS OTA Update

Nothing manual is required: `post-fs-data.sh` checks the live ELF Build-ID against `cache/offsets.bin` before `zygote64` and `hyos_spawner` start. If the Build-ID changed, it re-runs `resolve_flutter` automatically.

---

## Optional Configuration

Copy `config.conf.default` from the module directory to `/data/adb/hyper_no_halo/config.conf` and edit as needed (`1` = enabled, `0` = disabled):

```ini
hwui_bloom=1
hwui_miglass=1
flutter_bloom=1
flutter_icon_light=1
debug_log=0
```

Apply changes with a soft reboot (or force-stop target apps for HWUI-only changes).

Log tag: `HyperNoHalo` (`adb logcat -s HyperNoHalo`).

---

## Known Limitations

- **SystemUI Focus Notification shader**: `res/raw/bloom_stroke.sksl` (`RuntimeShader`) is not hooked yet.
- **Stripped ROMs**: If a future firmware strips `.gnu_debugdata` from `libhyper_os_flutter.so`, Flutter hooks are safely skipped (HWUI hooks still remain active).
- **Major ABI changes**: If Xiaomi changes `GenerateBloomStrokeTexture`'s out-param convention, renames the C++ symbols, or shifts `nSetMiGlass` float slot indices (`[24]/[28]/[29]`), affected hooks fail closed or skip safely until updated.
- **Only `arm64-v8a`** is supported.

---

## Building from Source

### GitHub Actions (Recommended)

CI builds both `module/bin/resolve_flutter` and `module/zygisk/arm64-v8a.so` using Android NDK and packages `HyperNoHalo-<version>.zip` automatically. Pushing a tag matching `v*` publishes a GitHub Release with the zip attached.

### Local Linux / macOS Build (Android NDK)

```bash
export ANDROID_NDK_HOME=/path/to/android-ndk
./build.sh
```

Output: `dist/HyperNoHalo-v1.0.0.zip`.

### Local Windows Build (`zig cc` or Android NDK)

```powershell
.\build.ps1
```

---

## Repository Structure

```text
.
├── src/
│   ├── hyper_no_halo.c       # Zygisk API v4 + Zygisk Next ZN_RUNTIME_HYOS module
│   ├── resolve_flutter.c     # Standalone ELF64 / .gnu_debugdata / ABI resolver
│   ├── offsets_format.h      # Shared binary cache format (HNH1)
│   ├── exports.map           # Restricts exported symbols to zygisk_module_entry & zn_module
│   └── freestanding/         # Minimal JNI/stub headers for freestanding builds
├── third_party/xz-embedded/  # Public-domain XZ/LZMA2 decoder
├── module/                   # KernelSU / Magisk / APatch module template
├── .github/workflows/        # NDK CI & release packaging
├── build.sh / build.ps1
└── LICENSE                   # MIT
```

---

## Credits & License

- [xz-embedded](https://github.com/tukaani-project/xz-embedded) (0BSD / Public Domain) for self-contained `.gnu_debugdata` decompression.
- [Zygisk](https://github.com/topjohnwu/Magisk) API v4 and [Zygisk Next](https://github.com/Dr-TSNG/ZygiskNext) `ZN_RUNTIME_HYOS` API v1.
- Licensed under the [MIT License](LICENSE).
