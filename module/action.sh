#!/system/bin/sh
MODDIR="${0%/*}"
FLUTTER_SO="/system_ext/lib64/libhyper_os_flutter.so"
CACHE_FILE="$MODDIR/cache/offsets.bin"
RESOLVER="$MODDIR/bin/resolve_flutter"
CFG="/data/adb/hyper_no_halo/config.conf"

echo "=== HyperNoHalo Status ==="
echo "Device : $(getprop ro.product.device) ($(getprop ro.product.model))"
echo "HyperOS: $(getprop ro.mi.os.version.incremental) / Android $(getprop ro.build.version.release)"
echo "Spawner: $([ -f /system_ext/bin/hyos_spawner ] && echo hyos_spawner || echo zygote64)"
echo "Config : $([ -f "$CFG" ] && echo custom || echo default)"
echo ""

if [ -x "$RESOLVER" ] && [ -f "$FLUTTER_SO" ]; then
  echo "--- Flutter Symbol Resolution ---"
  "$RESOLVER" "$FLUTTER_SO" -o "$CACHE_FILE" --check-cache
  if [ -f "$MODDIR/cache/resolver.log" ]; then
    echo ""
    echo "--- Last Boot Resolver Log ---"
    cat "$MODDIR/cache/resolver.log"
  fi
else
  echo "libhyper_os_flutter.so not present; HWUI hooks only."
fi
