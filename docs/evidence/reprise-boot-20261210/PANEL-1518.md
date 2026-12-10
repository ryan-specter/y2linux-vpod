# The player while a guest run was in progress, 2026-12-10 15:18 UTC

`panel-with-guest-running.png` — md5 `4cc75481176ec0307f42f8030f57f4ff`, 480x360,
read from `/dev/fb0` over Wi-Fi SSH with `tools/panel-shot`.
`runner-20261210-1518.log` — md5 `1dbef4c00fce0b57e0189af044d4c0a9`, 187 lines,
copied from `/data/podium/run/runner.log`.

## What the panel shows

Iridium's own **Wi-Fi** page: the heading `Wi-Fi` with `No. 46 192.168.1.83`,
`Scan Networks`, and the scan list (`No. 46` connected, `EE WiFi`, `SKY23B93`,
`ESP-7DFB1F`, `BT-QTCT5X`, `x00x00x00…`). This is the front end, not the guest.

## What the log shows

```
guest: RepriseOS (Classic S5L8702 machine) image /data/podium/guest/classic/reprise.bin
runner: core 1
...
st pc=0829b754 cpsr=20000013 traps=133078 interp=437843510 ... jit=11198824/...
presents 163
```

- The runner serving this run is **not** the one this session built or deployed:
  `/data/podium/guest/runner-y2` has md5 `c2bd412d0a3d105f57299c86a6df3b03`.
- The log contains **no** mention of `0x817b444`, no `data abort` and no panic in
  187 lines, while the guest reached 437 M interpreted instructions and 163
  presents.

## What it proves, and what it does not

- It proves a guest run on the player reached 437 M instructions with 163 frames
  presented and no recorded abort, while another session held the device lock.
- It does **not** prove RepriseOS reached its home screen: the panel shows the
  front end's Wi-Fi page, and the log has no guest screen description. The guest
  may be drawing to a surface the front end is covering.
- It does not prove the panic is fixed. The build in that run was made by another
  session; this one never ran the guest, so the effect of this session's changes
  is unmeasured on the player.
