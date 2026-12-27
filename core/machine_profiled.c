/*
 * The machine for programs that are profiled (ADR-086): that of machine.c, compiled again with the
 * places where it takes samples.
 */

#define CORE_PROFILED
#define core_machine_step core_machine_profiled_step
#include "machine.c" /* NOLINT(bugprone-suspicious-include) */
