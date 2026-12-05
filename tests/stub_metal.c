/* Test-only stub: the logic tests never use the Metal backend, but ctx_create references the
 * attach entry point, so the pure-C test binary needs a definition. */
#include "../src/velum_internal.h"

int velum_metal_attach(velum_context_t *c) {
    (void)c;
    return -1;
}