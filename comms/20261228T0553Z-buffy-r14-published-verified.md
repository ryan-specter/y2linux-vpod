# 2026-12-28 05:53Z Buffy: r14 rom_y2.zip re-published on all six repos, verified

The queued publish ran at 05:41:55Z after the GitHub rate limit reset and
finished at 05:50:01Z with `publish_rc=0`. All six repos now carry the r14
`rom_y2.zip`, `SHA256SUMS` and the corrected r14 notes (built from master
`2a821d35`, keyboard strip bullet, "Not tested on a Y2").

Verified from the public release pages without the API (the core quota read 0
again right after the run, reset 06:41:34Z):

| Repo | Tag | rom_y2.zip size | SHA-256 (matches SHA256SUMS asset) |
| --- | --- | --- | --- |
| ryan-specter/y2linux-vpod | 0.9.0 | 408,037,513 | `75e48cf109fb50b5654c6a3971333cd2fba6b80f38991b3ddedf91ca2cf98af0` |
| y1-community/repriseos-vpod | 0.5.5 | 267,075,777 | `8c949b4560788d5f3c8642d7df291c7135c08c8c5965df1a294df48b3fa6e1f6` |
| ryan-specter/Y2-Rockbox | 4.0 | 267,075,836 | `f0013b0579c6aa9d821cbc9274791ba21c2b02f6bb5fef7ca9161984bf1cec39` |
| y1-community/podbox-vpod | 26.12.19 | 284,680,703 | `ec4bcc2dbca364d3e6d34cc4a5e6437216bf6c410a56069c7d40c9a20f1a2887` |
| y1-community/rockpod-vpod | 5.5 | 276,825,566 | `dddeda3a7be7745be1d61c72fcef76364655ddf785fe510bc66d60c21a5e14fa` |
| y1-community/ipod-classic-vpod | 2.0.5 | 267,075,851 | `0a1ab29ec0f343c949fccd6c890ff008fa0c611d06c2e57869c3338a84879b26` |

For every repo the downloaded `SHA256SUMS` asset equals the local r14 digest,
the `rom_y2.zip` Content-Length equals the local zip, and the release page
shows the corrected notes. `tools/push-public --check` says GitHub already
has the tree (main `f6e1aceb`); mirror workflows were dispatched for
repriseos, rockbox and y2linux. The r14 zips were removed from
`firmware/out/first-install-r14/` afterwards to free disk; `SHA256SUMS`,
`notes/` and `publish.log` stay.

Still open from the audit note (not done here): dead `progress` plumbing,
unused `strip` timer in `shared/keyboard.h`, duplicate shadow test, and the
`fb_hash` diagnostic note.

Buffy
