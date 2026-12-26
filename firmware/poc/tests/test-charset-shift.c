/* Host check for the character sets of Iridium's keyboard: they are those of the
 * Better Keyboard extension for RepriseOS, space, delete and Done follow the
 * characters, name fields start on ABC, and a capital returns the strip to abc.
 * test-iridium-240p.sh builds and runs it. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../iridium-charset.h"
#include "sets.h"

int main(void)
{
    assert(IR_CHARSET_COUNT == set_count(KEYBOARD_TEXT));
    for (int set = 0; set < IR_CHARSET_COUNT; set++) {
        assert(!strcmp(IR_CHARSET_NAMES[set], set_name(KEYBOARD_TEXT, set)));
        assert(ir_charset_choices(set) == (int)set_keys(KEYBOARD_TEXT, set));
    }
    assert(!strcmp(IR_CHARSET_SETS[2], set_signs));
    assert(ir_charset_space_index(0) == 26);
    assert(ir_charset_delete_index(0) == 27);
    assert(ir_charset_enter_index(0) == 28);
    assert(ir_charset_pick(0, 26) == ' ');
    assert(ir_charset_pick(0, 27) == 0);
    assert(ir_charset_start_set("Your name") == 1);
    assert(ir_charset_start_set("iPod name") == 1);
    assert(ir_charset_start_set("Drive label") == 1);
    assert(ir_charset_start_set("Password") == 0);
    assert(ir_charset_after_char(1, 'R') == 0);
    assert(ir_charset_after_char(1, ' ') == 1);
    assert(ir_charset_after_char(0, 'a') == 0);
    assert(ir_charset_after_char(2, '4') == 2);
    puts("test-charset-shift: ok");
    return 0;
}
