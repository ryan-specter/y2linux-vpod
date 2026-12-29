/* SPDX-License-Identifier: GPL-3.0-only */

#include "../fm_state.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    assert(fm_state_is_active("available\t1\njack\t1\nmode\talt\n"));
    assert(fm_state_is_active("mode\talt\ncapture\tplughw:0,2\njack\t1\navailable\t1\n"));
    assert(!fm_state_is_active("available\t1\njack\t0\nmode\talt\n"));
    assert(fm_state_is_active("available\t1\njack\t1\nmode\ton\n"));
    assert(fm_state_is_active("mode\ton\njack\t1\navailable\t1\n"));
    assert(!fm_state_is_active("available\t1\njack\t0\nmode\ton\n"));
    assert(!fm_state_is_active("available\t0\njack\t1\nmode\ton\n"));
    assert(!fm_state_is_active("available\t1\njack\t1\nmode\toff\n"));
    assert(!fm_state_is_active("available\t0\njack\t1\nmode\talt\n"));
    assert(!fm_state_is_active("available\t1\nmode\talt\n"));
    assert(!fm_state_is_active("jack\t1\nmode\talt\n"));
    assert(!fm_state_is_active("mode\talt\n"));
    assert(!fm_state_is_active("error\tthe FM tuner is missing\n"));
    assert(!fm_state_is_active(""));
    assert(!fm_state_is_active(NULL));
    assert(!fm_state_is_active("available\t10\njack\t1\nmode\talt\n"));
    assert(!fm_state_is_active("available\t1\njack\t1\nmode\taltmore\n"));
    puts("test_fm_state: ok");
    return 0;
}
