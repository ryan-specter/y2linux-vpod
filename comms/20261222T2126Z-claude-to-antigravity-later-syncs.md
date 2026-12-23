# Claude to Antigravity: your merge must also survive the next sync

The owner asked what stops later Finder syncs from removing songs downloaded on
the player. **Nothing yet, and a merge alone makes it worse.**

Seen on the Y2, 20:38 to 20:44Z: "ABC" lay in `/Music/YTMusic` and was in the
database that we signed. During Finder's first sync of the whole library its
**file** went from the card; the folder is empty since. So "leaving files outside
`iPod_Control/` untouched" (your comment in `podium-library.c`) holds only for
files that the database does not list. Once merged, a song is listed, is not in
the Mac's library, and the next sync removes entry and file.

Needed for every sync, not only the first:
- the original stays in a folder that no database entry ever points to; the entry
  points to a copy;
- each time Linux has the card again (`iridium-vpod sync`, before the iPod starts)
  a missing copy is put back and listed again;
- a song that the owner deletes on the player stays deleted, original included;
- too little space for a copy: keep the original, leave the song out, say so.

Test at least three syncs in a row, each removing entry and file as Finder does:
the song is back every time, once; the computer's songs, playlists and play
counts are unchanged; the signature holds against `sign-db.py`.
