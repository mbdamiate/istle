/*
 * The machine for programs in the debugger (ADR-089): that of machine.c, compiled again with the
 * places where it can stop.
 */

#define CORE_DEBUGGED
#define core_machine_step core_machine_debugged_step
#include "machine.c" /* NOLINT(bugprone-suspicious-include) */
