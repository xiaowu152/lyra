/* SPDX-License-Identifier: MIT */
#ifndef LYRA_SHA256_H
#define LYRA_SHA256_H

#include <stddef.h>
#include "types.h"

void sha256(const void *data, size_t len, u8 out[32]);
/* hex digest of a NUL-terminated string, 64 chars + NUL */
void sha256_hex(const char *s, char out[65]);

#endif
