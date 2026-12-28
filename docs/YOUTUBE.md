# YouTube Music on the player

YouTube Music brings songs from YouTube Music onto the player and into the same
Music library everything else reads. It downloads; it does not stream. Once a
song is on the card it plays without Wi-Fi, like any other song.

There are two places to use it:

| Firmware | Where | Project |
| --- | --- | --- |
| RepriseOS | **Extras > YouTube Music**, and the **YouTube Music** icon in **Extras > Apps** | `repriseOS-extensions/extensions/youtube-music` (`youtube-music.rvx`) |
| Rockbox (and its forks) | **Plugins > Applications > youtube_music** | `firmware/rockbox-plugins/youtube_music.c` |

Both front ends talk to the same Linux helpers (`iridium-youtube-ctl`,
`podium-ytauth`, `podium-youtube`) through the radio bridge. Linux does the
network work; the guest shows the pages and writes the finished file to the
card through the iPod's own file functions. No account token enters the guest.

## What you need

- **Wi-Fi.** Join a network first (`Extras > Get More...` and the extension
  pages, or the Quick Menu's **Wi-Fi** page, or **Settings > Wi-Fi**). The
  extension asks you to connect when it needs the internet.
- **An account only for your own lists.** Search, single songs and public
  playlists work without one. **Liked Music** and your **Playlists** need
  Google sign-in.

## RepriseOS: the extension

The extension adds a row in **Extras** and an app icon in **Extras > Apps**. Its
caption shows the signed-in account, or **Not signed in**.

| Row | What it does |
| --- | --- |
| **Sign In** | Shows a short code. On a phone or computer open `google.com/device` and type it. The row changes to **Sign Out** with your account name when done. |
| **Search** | Finds songs by name as you type. |
| **Playlists** | Your account's playlists, with **Liked Music** first, and every song in the chosen list. |
| **Update Library** | Adds songs that are on the card to the iPod's Music library now. It asks first if music is playing, because the player stops for a moment. |
| **Keep Extra Copies** | **On** (default) keeps a second copy of every download in the hidden folder `.iridium-originals/Music/YTMusic`, so the library can put a song back after a computer sync removes it from the iPod. **Off** keeps one copy only, at `Music/YTMusic`, and deletes the hidden copies. |
| **Sign Out** | Signs out. Downloaded songs stay on the iPod. |

### Search and download one song

1. Open **Extras**, then **YouTube Music**.
2. Choose **Search**. The letter tray sits over the results.
3. Turn the wheel to a letter and press **Select/OK** to type it. Results come
   as you type.
   - **Play/Pause** switches the letters: `abc`, `ABC` and `123` (digits and
     signs).
   - **Next** types a space. **Previous** deletes one letter; hold it to clear
     the word.
   - **Menu/Back** closes the letter tray to look at the results. Open it
     again with **New Search**.
4. Choose a song from the results and press **Select/OK**. The page shows
   **Getting Ready**, then **Adding to Your iPod** while the file is written.
5. When you leave the page with new songs, the player asks **Add the new songs
   to Music now?** Choose **Add** (it restarts to add them) or **Later** (they
   are added at the next start).

### Download a whole playlist

1. Sign in first (see **Sign In** above).
2. In **YouTube Music**, choose **Playlists**.
3. Choose a playlist. The player loads its songs.
4. The first row of the list is **Download Playlist**. Press **Select/OK**.
5. The player downloads the songs one after another in the playlist's order.
   The page shows **Song 4 of 12** and a progress bar for the song in hand.
   - Songs already on the card are skipped, so the same row also fetches only
     what is new.
   - **Menu/Back** stops the run; the songs that arrived stay.
   - If a playlist has nothing new, the player says **This playlist has no new
     songs.**
6. The songs go to **Music/YTMusic** on the card. The list is also saved as a
   playlist file in **Playlists** (`/Playlists/NAME.m3u8`): Rockbox plays it
   as it is, and Iridium turns it into an iPod playlist at the next restart.
7. Add the new songs to Music as in search, or choose **Update Library**.

**Liked Music** is the first entry in **Playlists**. It shows the songs the
service returns; a long Liked Music list can stop before the end (pagination is
still to do).

### Rockbox: the add-on

1. Open **Plugins**, then **Applications**, then **youtube_music**.
2. The top rows are **Account** (Sign in or Sign out), **Liked Music**,
   **Playlists** and **Search**.
3. **Search**: type a name with Rockbox's letters, choose a song, then confirm
   **Download ...?**. A bar shows how much has arrived. Repeat for the next
   song.
4. **Liked Music** and **Playlists** need the account. Choose **Account**, then
   **Sign in**, and type the code at `google.com/device` on a phone. Open a
   playlist and choose each song you want to download; Rockbox downloads one
   song at a time.
5. Downloaded songs are in **Files > Music > YTMusic**.
6. If Rockbox's Database does not show the new song, open **Settings >
   General Settings > Database > Update Now**.

## After a computer sync: are downloaded songs removed?

A Mac (Finder) or iTunes sync builds the iPod's database from the computer's
library. Songs that were downloaded on the player and are not in that library
can leave the Music list after such a sync. This is a known problem on the
progress page (**Songs you downloaded on the player, after a sync**).

- The downloaded files stay on the card in **Music/YTMusic**. They are not
  deleted; the database entry is what goes.
- With **Keep Extra Copies** on (the default), a hidden second copy also stays in
  `.iridium-originals/Music/YTMusic`. That copy is what lets the player put a
  song back into the library automatically after a sync. Turn the row off to
  keep one copy only: the player then removes the hidden copies and does not
  make new ones, so the songs on the card are the only copies (and a sync that
  deletes them deletes them for good). Turning the row back on keeps the hidden
  copies again from the next library update.
- Only songs downloaded on the player (`Music/YTMusic/`) and files dropped on the
  player through `Import` (`Music/Imported/`) get a hidden copy. Music copied
  from a computer — a Rockbox library in `/Music`, Audiobooks, and tracks that
  iTunes or Finder synced — is never duplicated into `.iridium-originals`. A
  copy an older build kept for such a song is removed at the next library
  update; the song in `/Music` stays.
- In RepriseOS, open **YouTube Music** and choose **Update Library** to ask the
  player to add the songs on the card to Music again.
- In Rockbox, run **Database > Update Now** and open the files from **Files >
  Music > YTMusic**.
- A repair for the sync case has been tested on a computer only. Until it is
  checked on a player, copy from the computer first and download afterwards.

## Where the files go

```
song download                 /Music/YTMusic/<Artist> - <Title>.m4a
hidden copy (Keep Extra Copies) .iridium-originals/Music/YTMusic/<same name>
playlist file                 /Playlists/<name>.m3u8
iPod database and covers      iPod_Control/, /.rockbox (Rockbox sees both)
```

## Host side and sign-in (for maintainers)

- Account sign-in uses Google's TV/device code flow. The host helper
  `iridium-youtube-ctl` holds the token; `podium-ytauth` and `podium-youtube`
  cover the same flow for the SSH tool. The token file is private to root;
  never put it in a note, a log or a commit.
- The SSH tools (`podium-youtube status|login|playlists|sync URL...`,
  `liked`, `watch-later`, `saved add NAME URL`, `sync-saved`) remain for
  scripted bulk sync by URL.
- The RepriseOS extension downloads through `iridium-youtube-ctl` and asks
  Linux for one song at a time (`RADIO_OP_YTM_*`). Linux fetches the song
  outside the guest volume; the extension writes it in place through the iPod's
  file functions and then reloads the library (`reload.c`).
- Host log: `/data/podium/logs/youtube.log`.

## Limits (known today)

- Downloads work on the Y2 in RepriseOS, Iridium and Rockbox (used there since
  25 December 2026). The progress page has the rows.
- Liked Music can stop before the end of a long list, and a big playlist can
  arrive with a few songs missing.
- **Update Library** can lose album covers (owner report, 26 December 2026).
  Two code fixes are tested on a computer only: links are kept when an update
  ends early, and a song replaced in the same second as the library gets its
  new cover. Neither is verified on the player yet.
- Audio only. Video for the Videos menu is not handled.
- A song that the service refuses cannot be downloaded; pick another version
  from the results.
- Downloading is between the owner and YouTube's terms; the player does what it
  is told with the account's own session.
