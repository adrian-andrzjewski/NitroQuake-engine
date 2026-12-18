/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>

extern unsigned short original_cw;

void observer_fail(const char *expression, int line)
{
    __asm__ __volatile__("fnclex\n\tfldcw %0" : : "m" (original_cw));
    fprintf(stderr,"PARTICLE_FAIL LINE=%d CHECK=%s\n",line,expression);
    exit(1);
}
