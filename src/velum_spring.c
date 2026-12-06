/* Unconditionally stable damped spring. The implicit form used here cannot blow up for any
 * timestep, which matters because a menu frame can arrive after a long stall.
 *
 * Two rest scales exist. Layout springs move in display pixels, so they settle when they are
 * within a quarter of a dp; normalized springs (0..1 progress, option index, page progress)
 * would snap almost before they moved under that threshold, so they use their own, much
 * tighter band. `rest_pos`/`rest_vel` carry the choice; 0 means "the dp default". */
#include "velum_internal.h"

#define VELUM_REST_POS 0.25f   /* dp */
#define VELUM_REST_VEL 0.05f   /* dp/s */

/* A normalized spring must not snap before it has visibly travelled: 0.002 is below a
 * quarter of a pixel at 4K and above float noise. */
#define VELUM_UNIT_REST_POS 0.002f
#define VELUM_UNIT_REST_VEL 0.02f  /* per second */

static float rest_pos(const velum_spring_t *s) {
    return s->rest_pos > 0.0f ? s->rest_pos : VELUM_REST_POS;
}

static float rest_vel(const velum_spring_t *s) {
    return s->rest_vel > 0.0f ? s->rest_vel : VELUM_REST_VEL;
}

void velum_spring_init(velum_spring_t *s, float omega, float zeta, float x) {
    s->x = s->target = x;
    s->v = 0.0f;
    s->omega = omega > 0.0f ? omega : 24.0f;
    s->zeta = zeta > 0.0f ? zeta : 1.0f;
    s->rest_pos = VELUM_REST_POS;
    s->rest_vel = VELUM_REST_VEL;
}

void velum_spring_init_unit(velum_spring_t *s, float omega, float zeta, float x) {
    velum_spring_init(s, omega, zeta, x);
    s->rest_pos = VELUM_UNIT_REST_POS;
    s->rest_vel = VELUM_UNIT_REST_VEL;
}

void velum_spring_set(velum_spring_t *s, float target) { s->target = target; }

void velum_spring_snap(velum_spring_t *s, float x) { s->x = s->target = x; s->v = 0.0f; }

int velum_spring_rest(const velum_spring_t *s) {
    return fabsf(s->x - s->target) < rest_pos(s) && fabsf(s->v) < rest_vel(s);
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
    if (fabsf(s->x - s->target) < rest_pos(s) && fabsf(s->v) < rest_vel(s)) {
        s->x = s->target; s->v = 0.0f;
    }
}
