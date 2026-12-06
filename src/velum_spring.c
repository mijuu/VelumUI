/* Unconditionally stable damped spring. The implicit form used here cannot blow up for any
 * timestep, which matters because a menu frame can arrive after a long stall. */
#include "velum_internal.h"

#define VELUM_REST_POS 0.25f   /* dp */
#define VELUM_REST_VEL 0.05f   /* dp/s */

void velum_spring_init(velum_spring_t *s, float omega, float zeta, float x) {
    s->x = s->target = x;
    s->v = 0.0f;
    s->omega = omega > 0.0f ? omega : 24.0f;
    s->zeta = zeta > 0.0f ? zeta : 1.0f;
}

void velum_spring_set(velum_spring_t *s, float target) { s->target = target; }

void velum_spring_snap(velum_spring_t *s, float x) { s->x = s->target = x; s->v = 0.0f; }

int velum_spring_rest(const velum_spring_t *s) {
    return fabsf(s->x - s->target) < VELUM_REST_POS && fabsf(s->v) < VELUM_REST_VEL;
}

void velum_spring_step(velum_spring_t *s, float dt) {
    if (!(dt > 0.0f)) return;
    if (dt > 0.1f) dt = 0.1f;                 /* a stall is not a reason to explode */
    if (velum_spring_rest(s)) { velum_spring_snap(s, s->target); return; }

    const float w = s->omega, ww = w * w;
    const float hoo = dt * ww;               /* dt * omega^2 */
    const float hhoo = dt * hoo;             /* dt^2 * omega^2 */
    const float f = 1.0f + 2.0f * dt * s->zeta * w;
    const float inv = 1.0f / (f + hhoo);

    const float x = (f * s->x + dt * s->v + hhoo * s->target) * inv;
    const float v = (s->v + hoo * (s->target - s->x)) * inv;

    s->x = x; s->v = v;
    if (fabsf(s->x - s->target) < VELUM_REST_POS && fabsf(s->v) < VELUM_REST_VEL) {
        s->x = s->target; s->v = 0.0f;
    }
}