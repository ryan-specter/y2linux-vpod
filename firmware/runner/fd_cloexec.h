/* fd_cloexec.h: start a helper with only the descriptors it is given.
 *
 * cloexec_from(lo) marks every descriptor from `lo` up close-on-exec, so a
 * child about to exec() a helper (arecord, ffmpeg, date, the video helper)
 * passes on only stdio and whatever it dup2()s afterwards. A descriptor the
 * helper inherits by accident keeps a kernel object alive after the runner
 * exits: an inherited /dev/raw-gadget kept the USB controller bound for hours.
 *
 * Linux has close_range(CLOSE_RANGE_CLOEXEC) for this. Other hosts (the macOS
 * builds of the host tests) mark descriptors one at a time with fcntl, which
 * has the same effect below 1024. Include this after <unistd.h>, so a libc
 * that declares close_range is seen. Nothing is closed here: the marking only
 * takes effect at exec(), so a dup2() after it still works. */
#ifndef FD_CLOEXEC_H
#define FD_CLOEXEC_H

#include <fcntl.h>
#include <unistd.h>

static inline void cloexec_from(int lo)
{
#ifdef CLOSE_RANGE_CLOEXEC
    close_range((unsigned)lo, ~0U, CLOSE_RANGE_CLOEXEC);
#else
    for (int fd = lo; fd < 1024; fd++)
        fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif
}

#endif /* FD_CLOEXEC_H */
