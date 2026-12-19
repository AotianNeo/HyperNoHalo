#ifndef HYPER_NO_HALO_OFFSETS_FORMAT_H
#define HYPER_NO_HALO_OFFSETS_FORMAT_H

#include <stdint.h>

#define HNH_CACHE_MAGIC    0x31484E48u /* "HNH1" */
#define HNH_CACHE_VERSION  1u
#define HNH_MAX_BUILD_ID   32u

enum hnh_hook_id {
    HNH_HOOK_CANVAS_DRAW_BLOOM = 0,
    HNH_HOOK_DLDISP_DRAW_BLOOM = 1,
    HNH_HOOK_RENDER_BLOOM_OVERLAY = 2,
    HNH_HOOK_GEN_BLOOM_STROKE_TEX = 3,
    HNH_HOOK_SET_ICON_LIGHT_FFI = 4,
    HNH_HOOK_GET_ICON_LIGHT = 5,
    HNH_HOOK_COUNT = 6
};

#define HNH_FLAG_VALID       (1u << 0)
#define HNH_FLAG_ABI_CHECKED (1u << 1)

#define HNH_CFG_HWUI_BLOOM       (1u << 0)
#define HNH_CFG_HWUI_MIGLASS     (1u << 1)
#define HNH_CFG_FLUTTER_BLOOM    (1u << 2)
#define HNH_CFG_FLUTTER_ICON_LGT (1u << 3)
#define HNH_CFG_DEBUG_LOG        (1u << 4)
#define HNH_CFG_DEFAULT          (HNH_CFG_HWUI_BLOOM | HNH_CFG_HWUI_MIGLASS | \
                                  HNH_CFG_FLUTTER_BLOOM | HNH_CFG_FLUTTER_ICON_LGT)

typedef struct {
    uint64_t rva;
    uint32_t prologue0;
    uint32_t prologue1;
    uint32_t size;
    uint32_t flags;
} hnh_hook_entry_t;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t build_id_len;
    uint32_t hook_count;
    uint8_t  build_id[HNH_MAX_BUILD_ID];
    hnh_hook_entry_t hooks[HNH_HOOK_COUNT];
} hnh_offsets_cache_t;

#endif /* HYPER_NO_HALO_OFFSETS_FORMAT_H */
