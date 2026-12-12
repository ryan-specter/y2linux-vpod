# YouTube and YouTube Music on the player

`podium-youtube` brings songs from YouTube and YouTube Music onto the player
and into the same library everything else reads. There is one copy of each
track: the tool writes a file into the card's `Add-to-iPod` folder, the
library moves it into `Music` and lists it in the iPod database, and the tag
tree and Rockbox's view of the same volume see it too.

It has two front ends: the native **YouTube Music** screen on the player
(Tools > YouTube Music) and the `podium-youtube` command over SSH. It is not a
streaming player: it downloads, and the iPod software plays from its own disk
as usual. The native screen starts with **Sign in** when no account is
connected, then offers public search, account playlists and a library rescan;
the same three paths are reachable from the Quick Menu.

## What the player needs

| Program | Why | Where it goes |
|---|---|---|
| `yt-dlp` for ARMv7 | resolves a video or playlist and downloads the audio | `/data/podium/bin/yt-dlp`, `/data/bin/yt-dlp`, or `PATH` |
| `ffmpeg` (optional) | converts to AAC/M4A, writes tags, embeds the cover | `/data/bin/ffmpeg` (or `PATH`) |
| network | Wi-Fi from the Linux menu | — |

Without ffmpeg the tool takes YouTube's own M4A stream, which the iPod plays,
but it cannot re-encode a stream that only exists as Opus and cannot embed
cover art. With ffmpeg it always produces M4A with tags and a cover.

`firmware/poc/fetch-youtube-tools.sh` downloads the current yt-dlp ARMv7
release and checks it against the digest GitHub publishes. The build scripts
stage it into a package when it is present in `firmware/.cache/media-tools/`.
ffmpeg is not fetched automatically: there is no upstream static ARMv7 build
we can verify, so install one from the distribution or leave it out.

## Inside RepriseOS

The `youtube-music.rvx` extension adds **Music → YouTube Music**. Its Account
row starts the same Google device sign-in and shows the code and address on
the player; **Check sign-in** polls once. The screen also lists **Liked
Music**, the account's **Playlists** and a click-wheel **Search**. Choosing a
track queues `iridium-youtube-ctl download` on the host and returns at once, so
the UI stays responsive; the track appears in the library after the next
start, when the host ingests the drop folder. No password or token enters the
guest.

## Signing in

There are two ways to sign in for private playlists and Liked Music:

### 1. On-device code sign-in (`google.com/device`, recommended)

Create your own Google Cloud OAuth 2.0 client of type **TVs and Limited Input devices**
with the **YouTube Data API v3** enabled, then place the downloaded client credentials
at `/data/podium/youtube-oauth.json` (or pass `--youtube-oauth FILE` when building
an owner flash package):

```json
{
  "client_id": "YOUR_CLIENT_ID.apps.googleusercontent.com",
  "client_secret": "YOUR_CLIENT_SECRET"
}
```

Then choose **Tools → YouTube Music → Sign in** on the player (the Quick Menu's
YouTube Music row opens the same native screen), or run:

```sh
podium-youtube login        # prints URL + code, polls until authorized
podium-youtube playlists    # list your playlists (TSV)
podium-youtube download-playlist <ID> --rebuild
podium-youtube logout
```

Tokens are stored at `/data/podium/youtube-token.json` with mode `0600`.
Offline OAuth flow tests run via `sh firmware/poc/tests/test-ytauth.sh`.

### 2. Netscape `cookies.txt` fallback

For downloads where `yt-dlp` also needs browser session cookies, export a
Netscape-format `cookies.txt` for `youtube.com` and run:

```sh
podium-youtube cookies /media/sd/cookies.txt
```

The file is copied to `/data/podium/youtube-cookies.txt` with mode 0600 and is
never printed, logged or committed. To sign out, delete that file. A
`cookies.txt` carries a session: treat it like a password and do not leave the
original on the card.

## Commands

```sh
podium-youtube status                      # tools, sign-in, counts
podium-youtube list URL                    # entries of a playlist or channel
podium-youtube sync URL...                 # download into the drop folder
podium-youtube sync --limit 10 URL         # first ten entries
podium-youtube sync --dry-run URL          # list, download nothing
podium-youtube sync --rebuild URL          # update the iPod database now
podium-youtube liked                       # Liked Music (list=LM)
podium-youtube watch-later                 # Watch Later (list=WL)
podium-youtube saved add NAME URL          # remember a playlist
podium-youtube saved list
podium-youtube saved remove NAME
podium-youtube sync-saved [NAME]           # everything, or one playlist
```

`sync` accepts any URL yt-dlp understands: a video, a playlist (public or,
with the cookies file, private), a channel, or a channel's playlists tab.
`liked` and `watch-later` are shortcuts for the account's own two lists.

Downloaded tracks are already fetched tracks: yt-dlp's archive file
(`/data/podium/youtube-archive.txt`) records each video id, so syncing the same
playlist again downloads only what is new.

## Where the files go

```
/media/sd/Add-to-iPod/<title> [<id>].m4a      the download
        |
        | podium-library --ingest (front end start, or --rebuild)
        v
/media/sd/Music/<file>                        the one copy of the track
        |
        +-- iPod_Control/Music/Fnn/PODnnnn      what the iPod database names
        +-- /data/podium/library-views/...      symlinks by artist and genre
        +-- .rockbox on the vPod drive          Rockbox's own scan
```

The ingest moves the file, so the card does not hold it twice.

## Rebuilding the library

The iPod software owns its database while it runs. The front end ingests the
drop folder and rebuilds the database at each start, while the guest is
stopped, so a download shows up after the next start. `--rebuild` does it
immediately when the guest is not running; if it is, the tool says so and the
next start still picks the file up.

## Limits

- Playlist *discovery* in the SSH tool is by URL. The RepriseOS screen lists
  the account's playlists and Liked Music; the SSH tool still saves URLs with
  `saved add`, and Watch Later has a shortcut because its id is fixed.
- The RepriseOS screen queues one track at a time. It does not show download
  progress or a failure that happens after the queue reply; the host log
  `/data/podium/logs/youtube.log` has the reason.
- Audio only. Video for the iPod's Videos menu is not handled.
- The on-device screen and the SSH tool share the same token file; either can
  sign in or out.
- yt-dlp is updated by replacing the binary; YouTube changes its client
  regularly, so a stale yt-dlp is the usual cause of a sudden failure.
- Downloading is between the owner and YouTube's terms; the player only does
  what it is told with the account's own session.
