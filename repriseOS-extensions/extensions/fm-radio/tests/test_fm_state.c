/* SPDX-License-Identifier: GPL-3.0-only */

#include "../fm_state.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    assert(fm_state_is_alt("available\t1\njack\t1\nmode\talt\n"));
    assert(fm_state_is_alt("mode\talt\ncapture\tplughw:0,2\njack\t1\navailable\t1\n"));
    assert(!fm_state_is_alt("available\t1\njack\t0\nmode\talt\n"));
    assert(!fm_state_is_alt("available\t1\njack\t1\nmode\ton\n"));
    assert(!fm_state_is_alt("available\t1\njack\t1\nmode\toff\n"));
    assert(!fm_state_is_alt("available\t0\njack\t1\nmode\talt\n"));
    assert(!fm_state_is_alt("available\t1\nmode\talt\n"));
    assert(!fm_state_is_alt("jack\t1\nmode\talt\n"));
    assert(!fm_state_is_alt("mode\talt\n"));
    assert(!fm_state_is_alt("error\tthe FM tuner is missing\n"));
    assert(!fm_state_is_alt(""));
    assert(!fm_state_is_alt(NULL));
    assert(!fm_state_is_alt("available\t10\njack\t1\nmode\talt\n"));
    assert(!fm_state_is_alt("available\t1\njack\t1\nmode\taltmore\n"));
    puts("test_fm_state: ok");
    return 0;
}
