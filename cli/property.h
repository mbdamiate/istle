#ifndef PROPERTY_H
#define PROPERTY_H

#include "istle.h"

/*
 * The inputs of properties (ADR-071). A generator makes an input out of choices, which are numbers:
 * random ones, or those of an earlier run. The same choices make the same input, and smaller ones
 * make a simpler input.
 */

struct cli_choices {
    uint64_t *items;
    size_t count;
};

/* Defines property and its generators, when something first uses one of them (ADR-062). */
istle_status cli_property_names_init(istle_context *context);

/* What property calls with its name, nil and its body, as test calls register-test. In test.c. */
istle_function cli_register_property;

/*
 * Starts a run, whose generators take these choices, and zeros after them, or random ones from the
 * seed if there are none. The choices are read until the run ends.
 */
void cli_property_start(const struct cli_choices *choices, uint64_t seed);

/* Whether the generators of this run gave all the inputs, and its body started. */
bool cli_property_has_inputs(void);

/* The choices that the generators of this run took. */
struct cli_choices cli_property_copy_choices(void);

/* A line for each input of this run, with its name, in new memory of istle_allocate. */
char *cli_property_show_inputs(istle_context *context);

/* Ends the run. Call it before its context goes away. */
void cli_property_end(void);

enum cli_attempt {
    CLI_ATTEMPT_PASSES,
    CLI_ATTEMPT_FAILS, /* as the property failed first */
    CLI_ATTEMPT_LAST   /* it does not count, and there is no time for others */
};

/* Runs a property with the choices, and puts in their place those that its generators took. */
typedef enum cli_attempt cli_attempt_function(struct cli_choices *choices, void *data);

/* Looks for the simplest choices that still fail, from some that do, and puts them in their place.
 */
void cli_choices_shrink(struct cli_choices *choices, cli_attempt_function *attempt, void *data);

#endif
