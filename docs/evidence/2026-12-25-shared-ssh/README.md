# Mac to Y2: parallel read-only SSH

Use `tools/y2 ssh 'date -u; uptime'` from this checkout. Put just the
current Wi-Fi hostname or address in `.cache/y2-host` (ignored). `Y2_HOST`,
`Y2_USER` and `Y2_KEY` override local defaults. `tools/council doctor` uses
the same player settings. Verify the host in OpenSSH before unattended use.
No keys, settings or credentials are installed on the player.

The overlap check opens two independent `tools/y2 ssh` clients. Each
reports its PID and start time, then blocks on stdin (`read -r go`).
The Mac releases both only after both have reported ready. Each then
prints its end time. No guest, gadget, disk or lock changes are involved.

MacBookAir, 2026-12-25, checkout `68d30682` with working-tree Git blobs
`tools/y2` `297e66fe`, `tools/peers` `008b752e`, `tools/council` `1aacbf1b`.
No firmware build or deployment. `tools/test-council-mail` and
`tools/mailbox selftest` passed.

Each client ran this command with its own stdin pipe:

```sh
tools/y2 ssh 'echo ready $$ $(date -u +%FT%TZ); read -r go && echo end $$ $(date -u +%FT%TZ)'
```

```text
Mac 2026-12-25 17:36:22.979957+00:00
client 18879 ready 28258 2026-12-25T17:36:22Z
client 18880 ready 28257 2026-12-25T17:36:22Z
camera client-A 0
camera client-B 0
camera doctor 0
machine=mac os=Darwin claude=none
linux unreachable
mac local
player reachable
client 18879 end 28258 2026-12-25T17:36:39Z exit 0
client 18880 end 28257 2026-12-25T17:36:39Z exit 0
```

`tools/council doctor` ran while both clients were open. `claude=none`
refers to this shell's PATH, not the already running Desktop session.
`tools/cam-shot` captured `client-A.png`, `client-B.png` and `doctor.png`
during the overlap. All show the Videos menu with Movies selected. This
is a connectivity test, not a GUI test; Classic not tested on real hardware.
The two shells were launched by one Mac harness, not two independent agents.
