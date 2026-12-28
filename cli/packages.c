#include "cli.h"

/* istle packages (ADR-092), a program written in Istle that is part of the executable. */

const char cli_packages_source[] = {
#include "packages_source.inc"
};

const size_t cli_packages_source_length = sizeof cli_packages_source;
