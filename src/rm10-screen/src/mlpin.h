/* Writes or clears the Moonlight pairing PIN file read by rm10-moonlight. */
#pragma once

#include <stdbool.h>

bool mlpin_submit(unsigned seq, const char *id, const char *pin);
void mlpin_clear(void);
