/* The previewer's host-side demo model, shared by the macOS previewer and the Android harness.
 *
 * The library only reports action ids and value changes; the host owns what they mean. This file
 * is that host: importing a cheat file swaps the page, every change keeps the file's badge honest,
 * and the scenario verbs (import, disable-all, clear, refill arrows) do what a real game host
 * would do after parsing the file. It knows nothing about windows, input or GPUs. */
#ifndef VELUM_PREVIEW_DEMO_HOST_H
#define VELUM_PREVIEW_DEMO_HOST_H

#include "velum.h"

typedef struct velum_demo_t {
    const velum_api_t *api;
    velum_context_t *ctx;
} velum_demo_t;

/* Rebuild the "N of 6 active" badge and the disable-all row from the scenario's cheat state. */
void velum_demo_refresh(velum_demo_t *d);
/* Write an integer value the way the scenarios do. */
void velum_demo_set_value(velum_demo_t *d, const char *id, int32_t value);
/* cfg.on_change and cfg.on_action bodies; `user` is a velum_demo_t *. */
void velum_demo_on_change(void *user, const char *item_id, velum_value_t value);
void velum_demo_on_action(void *user, const char *item_id);

#endif