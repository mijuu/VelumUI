/* The previewer's scenario data: a realistic bilingual ported-game settings tree.
 *
 * This is the host side of the library, not the library itself: it lives here so the previewer's
 * Cocoa/Metal file stays about rendering and input, and so the tree can be built, inspected or
 * reused by another host without dragging in a framework. Strict C11, no framework headers.
 *
 * Storage is host-owned and outlives every call: velum_set_schema copies into the context, but
 * it reads these arrays during the call, so they must stay alive for as long as the menu is up.
 */
#ifndef VELUM_SCENARIOS_H
#define VELUM_SCENARIOS_H

#include "velum.h"

/* How many cheat codes the imported file holds; the counter chrome divides by it. */
#define VELUM_SCENARIO_CHEAT_TOTAL 6

/* One bilingual label. */
typedef struct { const char *en, *zh; } str2;

/* Scenario switches, set once from the command line before velum_scenario_build(). */
extern int velum_scenario_zh;
extern const char *velum_scenario_long_labels;
extern int velum_scenario_long_segmented;
extern int velum_scenario_edge;
extern int velum_scenario_cheats_loaded;
extern int velum_scenario_cheats_legacy;

/* The finished schema is host-owned, exactly like the arrays behind it. */
extern velum_schema_t velum_scenario_schema;
extern velum_item_t velum_scenario_cheat_items[];
/* How many of those items the imported page currently holds. */
extern int velum_scenario_cheat_count;
extern velum_page_t velum_scenario_page_cheats_empty;
extern velum_page_t velum_scenario_page_cheats_loaded;

/* Picks the language of a bilingual label. */
const char *velum_scenario_str(str2 s);
/* How many cheat switches are on: the host answers this from its own state; the library never
 * inspects values to build chrome. */
int velum_scenario_cheats_active(void);
/* Rebuilds every page from the switches above. Call after setting them. */
void velum_scenario_build(void);

#endif /* VELUM_SCENARIOS_H */
