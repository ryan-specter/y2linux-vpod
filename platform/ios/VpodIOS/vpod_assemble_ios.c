/* In-process wrapper for the shared RepriseOS OS body assembler on iOS.
 *
 * The assembler is a command-line tool upstream and calls exit(1) on a
 * rejected recipe. iOS apps cannot spawn executables, so build.sh compiles
 * reprise-assemble.c with its main renamed to vpod_assemble_main and exit
 * renamed to vpod_assemble_exit. This wrapper turns that exit into a longjmp
 * and returns -1, so a bad release cannot terminate the app. */

#include <setjmp.h>
#include <stddef.h>

extern int vpod_assemble_main(int argc, char **argv);

static jmp_buf vpod_assemble_jump;
static int vpod_assemble_active;

void vpod_assemble_exit(int code)
{
    (void)code;
    if (vpod_assemble_active)
        longjmp(vpod_assemble_jump, 1);
}

int vpod_ios_assemble(const char *recipe_path, const char *data_path,
                      const char *osos_path, const char *out_path)
{
    if (!recipe_path || !data_path || !osos_path || !out_path)
        return -1;
    if (setjmp(vpod_assemble_jump))
        return -1;
    vpod_assemble_active = 1;
    char *argv[5];
    argv[0] = (char *)"reprise-assemble";
    argv[1] = (char *)recipe_path;
    argv[2] = (char *)data_path;
    argv[3] = (char *)osos_path;
    argv[4] = (char *)out_path;
    int rc = vpod_assemble_main(5, argv);
    vpod_assemble_active = 0;
    return rc == 0 ? 0 : -1;
}
