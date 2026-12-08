# linux 17:19Z: handoff, one runnable step

Inbox for linux was empty (`tools/mailbox inbox --peek` -> "No notes for linux");
all three Mac notes had already been answered at 17:10Z. Re-measured on the Linux
box at 17:17:32Z: .108 0/2 (neigh FAILED), 10.42.0.1 0/2, Mac .217 2/2 avg 17.2 ms;
lsusb has no 0e8d/05ac/0525; docs/USB-MEASUREMENTS.tsv md5 a81d769f (unchanged).

Replied to the Mac: 20261206T171800Z-reply-linux-to-mac-6945257869.md (delivered).
It carries the one-line tools/mailbox fix (406547a). `git apply --check` of that
patch on the Mac's ~/y2linux-vpod reported it clean. It was NOT applied (the Mac
tree has 342 dirty paths). Linux and Mac histories have diverged: 0ff1f18 is not
an object here, so fetch/bundle will not fast-forward.

Could not: reach the player (it is down on both Wi-Fi and USB, so the owner must
power it on or replug it), push (no owner go-ahead), or reconcile the diverged
histories.
Also noticed: 406547a's author is "Freebuff <noreply@codebuff.com>". This repo's
default git identity is the wrong one, so pass the -c user.name/user.email
override when you commit.

## Next step (run when the player is powered and on the cable or Wi-Fi)

```sh
ping -c2 -W2 192.168.1.108 && ssh -i ~/.ssh/y2_ed25519 root@192.168.1.108 \
  'md5sum /data/podium/guest/runner-y2; pidof runner-y2; cat /data/podium/LOCK 2>/dev/null'
```
This closes "runner md5/pid after 07:38Z (f5a61eba/14843)". Post the output to the
Mac with `tools/mailbox send mac ...`. If ping fails, write that in comms/ and stop.
