#include <libkern/OSCacheControl.h>
#include <stddef.h>
/* Device builds: libSystem on iOS does not export __clear_cache (the
 * simulator SDK's does). The shared runner's __builtin___clear_cache calls
 * lower to it on arm64; forward to the OS instruction-cache flush. */
void __clear_cache(void *begin, void *end) {
    sys_icache_invalidate(begin, (size_t)((char *)end - (char *)begin));
}
