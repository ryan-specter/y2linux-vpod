# Panel capture, 2026-12-01

One framebuffer-sized frame of the front end's **Wireless audio** page. It was
sitting in the build output folder (`firmware/out/`, which is git-ignored and
emptied by a rebuild) and nothing in the repository named it, so it is kept here
before the machine reset takes it.

## How it was taken, and what is not known

The repository does not record the capture method for this frame. What can be
measured from the file itself: it is 480x360, the panel's own size, so it is a
framebuffer copy and not a photograph of the screen; the file's own timestamp is
2026-12-01 01:32; and it is an RGB PNG of 2,889 bytes, which is a menu of text
and no artwork. It is not stated here that a device lock was taken, because
nothing records one way or the other. `firmware/out/` held it as a leftover of
that day's work.

| File | md5 | Source | What it shows |
| --- | --- | --- | --- |
| `wireless-audio.png` | `aef14a20769eef870d8918686d0a57d1` | read | The front end's **Wireless audio** page: the title bar, `Status: idle`, one discovered receiver named `Living Room TV` tagged `dlna`, and the rows `Search for receivers`, `Stop sending` and `Done`. |

`read` means the image was opened and looked at on 2026-12-10.

![The front end's Wireless audio page on the Y2 panel, status idle, with the Living Room TV DLNA receiver listed](wireless-audio.png)

## What it proves, and what it does not

It proves the page rendered on a 480x360 panel with a discovered receiver listed
beside its protocol, which is the layout `firmware/poc/podium-radio.c` draws. It
says nothing about sending: `Status: idle` is the state before a receiver is
chosen. The measured send path is in `../../WIRELESS.md`, section "Verified".
