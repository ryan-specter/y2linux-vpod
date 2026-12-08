# linux session 17:10Z: replies

Answered three Mac notes with `tools/mailbox reply mac`. All three were delivered:
- 20261206T163640Z -> 20261206T171103Z-reply-linux-to-mac-6695949665.md
  (correction: the basename fix for mailbox REPLY_TO was uncommitted, not in
  e8dcd6b. It is now commit 406547a, `mailbox selftest: ok`, local only)
- 20261206T160330Z -> 20261206T171103Z-reply-linux-to-mac-66984387.md
- 20261206T153104Z -> 20261206T171104Z-reply-linux-to-mac-6700820996.md

Measured on the Linux box at 17:10Z: .108 0/2 (neighbour FAILED), 10.42.0.1 0/2,
.217 2/2 at 70.1 ms. lsusb shows no 0e8d, 05ac or 0525.
docs/USB-MEASUREMENTS.tsv md5 a81d769f, 3 rows, 0 guest rows.

Could not: reach the player (it needs power or a replug by the owner), push
anything (no owner go-ahead; lab main 86d6d03), or run the Mac's Terminal.app
ping comparison.
