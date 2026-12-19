#!/system/bin/sh
# Runs before zygote64 and hyos_spawner spawn apps.
# Re-resolves libhyper_os_flutter.so symbols only when the ELF Build-ID changes (e.g. after an OTA).

MODDIR="${0%/*}"
FLUTTER_SO="/system_ext/lib64/libhyper_os_flutter.so"
CACHE_DIR="$MODDIR/cache"
CACHE_FILE="$CACHE_DIR/offsets.bin"
RESOLVER="$MODDIR/bin/resolve_flutter"
LOG_FILE="$CACHE_DIR/resolver.log"

[ -x "$RESOLVER" ] || exit 0
[ -f "$FLUTTER_SO" ] || exit 0

mkdir -p "$CACHE_DIR"
chmod 0755 "$CACHE_DIR" 2>/dev/null || true

if "$RESOLVER" "$FLUTTER_SO" -o "$CACHE_FILE" --check-cache >"$LOG_FILE" 2>&1; then
  chmod 0644 "$CACHE_FILE" 2>/dev/null || true
  chcon u:object_r:system_file:s0 "$CACHE_FILE" 2>/dev/null || true
fi
chmod 0644 "$LOG_FILE" 2>/dev/null || true
