/* The test runner: the suites run in one fixed order, so a failure reads the same as it always
 * has, and the whole run reports one check total. */
#include "test_harness.h"

int main(void) {
    printf("velum core tests\n");
    build_schema();
    run_suite_motion();
    run_suite_input();
    run_suite_layout();
    run_suite_surfaces();
    run_suite_schema_abi();

    printf("%d checks, %d failed\n", g_checks, g_fail);
    printf("%s\n", g_fail ? "TESTS FAILED" : "ALL TESTS PASSED");
    return g_fail ? 1 : 0;
}