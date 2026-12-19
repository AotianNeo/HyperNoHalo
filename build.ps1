param(
    [string]$NdkHome = $env:ANDROID_NDK_HOME,
    [string]$JdkHome = $env:JAVA_HOME,
    [string]$StubsDir = ""
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$Xz = Join-Path $Root "third_party/xz-embedded"
$XzSrc = @(
    (Join-Path $Xz "xz_crc32.c"),
    (Join-Path $Xz "xz_crc64.c"),
    (Join-Path $Xz "xz_dec_lzma2.c"),
    (Join-Path $Xz "xz_dec_stream.c")
)

New-Item -ItemType Directory -Force -Path "$Root/module/bin", "$Root/module/zygisk", "$Root/dist" | Out-Null

if ($NdkHome -and (Test-Path "$NdkHome/toolchains/llvm/prebuilt")) {
    $HostTag = (Get-ChildItem "$NdkHome/toolchains/llvm/prebuilt" | Select-Object -First 1).Name
    $Cc = "$NdkHome/toolchains/llvm/prebuilt/$HostTag/bin/aarch64-linux-android29-clang.cmd"
    $Strip = "$NdkHome/toolchains/llvm/prebuilt/$HostTag/bin/llvm-strip.exe"
    & $Cc -Os -fPIE -pie -DXZ_DEC_ANY_CHECK -DXZ_USE_CRC64 -I $Xz -I "$Root/src" "$Root/src/resolve_flutter.c" @XzSrc -o "$Root/module/bin/resolve_flutter"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $Strip --strip-all "$Root/module/bin/resolve_flutter"
    & $Cc -shared -fPIC -O2 -nostdlib -ffreestanding -fno-stack-protector -fvisibility=hidden `
        -I "$Root/src/freestanding" -I "$Root/src" `
        "$Root/src/hyper_no_halo.c" -lc -ldl -llog `
        "-Wl,--version-script=$Root/src/exports.map" "-Wl,-z,max-page-size=16384" "-Wl,--no-undefined" `
        -o "$Root/module/zygisk/arm64-v8a.so"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    & $Strip --strip-unneeded "$Root/module/zygisk/arm64-v8a.so"
} else {
    if (-not (Get-Command zig -ErrorAction SilentlyContinue)) {
        throw "Set ANDROID_NDK_HOME or install zig."
    }
    if (-not $JdkHome) {
        $JdkHome = (Get-ChildItem "C:\Users\$env:USERNAME\Tools\jdk-*" -Directory -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
    }
    if (-not $JdkHome -or -not (Test-Path "$JdkHome/include/jni.h")) {
        throw "Set JAVA_HOME to a JDK containing include/jni.h."
    }
    if (-not $StubsDir -or -not (Test-Path "$StubsDir/libc.so")) {
        throw "When building with zig without ANDROID_NDK_HOME, pass -StubsDir containing bionic libc.so, libdl.so, liblog.so stubs."
    }
    zig cc -target aarch64-linux-musl -static -Os -s -DXZ_DEC_ANY_CHECK -DXZ_USE_CRC64 -I $Xz -I "$Root/src" `
        "$Root/src/resolve_flutter.c" @XzSrc -o "$Root/module/bin/resolve_flutter"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    zig cc -target aarch64-linux-none -shared -fPIC -O2 -nostdlib -ffreestanding -fno-stack-protector -fvisibility=hidden `
        -I "$Root/src/freestanding" -I "$Root/src" -I "$JdkHome/include" `
        "$Root/src/hyper_no_halo.c" "$StubsDir/libc.so" "$StubsDir/libdl.so" "$StubsDir/liblog.so" `
        "-Wl,--version-script=$Root/src/exports.map" "-Wl,-z,max-page-size=16384" "-Wl,--no-undefined" `
        -o "$Root/module/zygisk/arm64-v8a.so"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

$Ver = (Get-Content "$Root/module/module.prop" | Where-Object { $_ -match '^version=' }) -replace '^version=', ''
$ZipPath = Join-Path $Root "dist/HyperNoHalo-$Ver.zip"
if (Test-Path $ZipPath) { Remove-Item -Force $ZipPath }
# Use Python zipfile so Unix forward slashes and executable modes are preserved cleanly
$py = @"
import os, zipfile
root = r'$Root/module'
out = r'$ZipPath'
exec_paths = {'bin/resolve_flutter', 'customize.sh', 'post-fs-data.sh', 'action.sh', 'META-INF/com/google/android/update-binary'}
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for dp, _, fns in os.walk(root):
        for fn in sorted(fns):
            full = os.path.join(dp, fn)
            rel = os.path.relpath(full, root).replace(os.sep, '/')
            if rel.startswith('cache/'):
                continue
            zi = zipfile.ZipInfo(rel)
            zi.compress_type = zipfile.ZIP_DEFLATED
            mode = 0o755 if rel in exec_paths else 0o644
            zi.external_attr = (0o100000 | mode) << 16
            with open(full, 'rb') as f:
                z.writestr(zi, f.read())
print('Packaged:', out, os.path.getsize(out), 'bytes')
"@
python -c $py
