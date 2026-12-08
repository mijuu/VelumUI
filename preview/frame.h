/* Procedural game frames for the preview hosts.
 *
 * The menu is an overlay over a frozen game picture. The preview hosts therefore need a frame
 * with structure, highlights and fine detail for the frosted glass to blur. Every scene here is
 * generated from math at upload time: no image file, no third-party art, no network. The same
 * source is compiled into the macOS previewer and the Android harness so the two hosts show the
 * same picture.
 */
#ifndef VELUM_PREVIEW_FRAME_H
#define VELUM_PREVIEW_FRAME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum velum_preview_scene_t {
    VELUM_PREVIEW_SCENE_CASTLE  = 0,  /* moonlit keep above a foggy valley */
    VELUM_PREVIEW_SCENE_DESERT  = 1,  /* dunes, a mesa ruin and a low sun */
    VELUM_PREVIEW_SCENE_VOLCANO = 2,  /* basalt field with lava veins */
    VELUM_PREVIEW_SCENE_ORBIT   = 3,  /* a planet in the corner and stars */
    VELUM_PREVIEW_SCENE_COUNT
} velum_preview_scene_t;

#define VELUM_PREVIEW_SCENE_DEFAULT VELUM_PREVIEW_SCENE_CASTLE

const char *velum_preview_scene_name(velum_preview_scene_t scene);
/* -1 for an unknown name. */
int velum_preview_scene_from_name(const char *name);

/* Fills `px` with w*h tightly packed RGBA8, top-down. Deterministic for a given size and scene. */
void velum_preview_frame(uint8_t *px, int w, int h, velum_preview_scene_t scene);

#ifdef __cplusplus
}
#endif
#endif /* VELUM_PREVIEW_FRAME_H */