/* Host check for the shared Iridium character strip: Space, Delete, Enter,
 * name fields start on ABC, and a capital letter returns the strip to abc. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../iridium-charset.h"

int main(void)
{
    assert(ir_charset_space_index(0) == 26);
    assert(ir_charset_delete_index(0) == 27);
    assert(ir_charset_enter_index(0) == 28);
    assert(ir_charset_pick(0, 26) == ' ');
    assert(ir_charset_pick(0, 27) == 0);
    assert(ir_charset_pick(3, 0) == '!');
    assert(strchr(IR_CHARSET_SETS[3], '@') && strchr(IR_CHARSET_SETS[3], '#'));
    assert(ir_charset_start_set("Your name") == 1);
    assert(ir_charset_start_set("iPod name") == 1);
    assert(ir_charset_start_set("Drive label") == 1);
    assert(ir_charset_start_set("Password") == 0);
    assert(ir_charset_start_set("Search YouTube") == 0);
    assert(ir_charset_after_char(1, 'R') == 0);
    assert(ir_charset_after_char(1, ' ') == 1);
    assert(ir_charset_after_char(0, 'a') == 0);
    assert(ir_charset_after_char(2, '4') == 2);
    puts("test-charset-shift: ok");
    return 0;
}
