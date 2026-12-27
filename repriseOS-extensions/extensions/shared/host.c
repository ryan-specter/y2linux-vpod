/* SPDX-License-Identifier: GPL-3.0-only */

#include "host.h"
#include <stddef.h>

static int here;

int host_init(rv_extension_handle self)
{
    struct rv_file *file = NULL;
    char c = 0;
    uint32_t got = 0;

    here = 0;
    if (self && rv_file_open(self, ".y2", RV_FILE_READ, &file) == RV_OK && file &&
        rv_file_read(self, file, &c, 1, &got) == RV_OK && got == 1 && c == '1')
        here = 1;
    if (file)
        rv_file_close(self, file);
    return here;
}

int host_here(void)
{
    return here;
}
