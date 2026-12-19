#!/system/bin/sh
# HyperNoHalo module installer (KernelSU / Magisk / APatch)

if [ "$ARCH" != "arm64" ]; then
  abort "! HyperNoHalo only supports arm64-v8a devices."
fi

ui_print "- Installing HyperNoHalo..."

mkdir -p "$MODPATH/cache"
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/bin/resolve_flutter" 0 0 0755
set_perm "$MODPATH/post-fs-data.sh" 0 0 0755
set_perm "$MODPATH/action.sh" 0 0 0755

FLUTTER_SO="/system_ext/lib64/libhyper_os_flutter.so"
if [ -f "$FLUTTER_SO" ]; then
  ui_print "- Resolving HyperOS Flutter symbols from $FLUTTER_SO..."
  if "$MODPATH/bin/resolve_flutter" "$FLUTTER_SO" -o "$MODPATH/cache/offsets.bin" --force >/tmp/hnh_install.log 2>&1; then
    while IFS= read -r line; do
      ui_print "  $line"
    done < /tmp/hnh_install.log
    chmod 0644 "$MODPATH/cache/offsets.bin"
    chcon u:object_r:system_file:s0 "$MODPATH/cache/offsets.bin" 2>/dev/null || true
  else
    ui_print "! Warning: could not resolve Flutter symbols on this ROM."
    ui_print "  HWUI hooks (SystemUI/Settings/apps) will still work."
    while IFS= read -r line; do
      ui_print "  $line"
    done < /tmp/hnh_install.log
  fi
  rm -f /tmp/hnh_install.log
else
  ui_print "- No libhyper_os_flutter.so detected; enabling HWUI hooks only."
fi

if [ -f /system_ext/bin/hyos_spawner ]; then
  ui_print "- Detected hyos_spawner (HyperOS 4+)."
  ui_print "  Requires Zygisk Next 1.5.3+ for com.miui.home Flutter hooks."
fi

if [ ! -f /data/adb/hyper_no_halo/config.conf ]; then
  ui_print "- Tip: optional config template is at $MODPATH/config.conf.default"
fi

ui_print "- Done. A soft reboot (or full reboot) activates the hooks."
