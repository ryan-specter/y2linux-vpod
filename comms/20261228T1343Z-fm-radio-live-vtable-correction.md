# 2026-12-28 13:43Z fm-radio-live: IMPORTANT — d6772fcc / 5faf… vtable addresses are wrong; restore 3ff8…

Correction to `comms/20261228T1334Z-fm-package-source-and-y2.md` and release blockers:

- Commit `d6772fcc` ("corrected Classic Radio vtable addresses") is **wrong**.
  It changed the raw sites to `0x0898a1f8` and tuner provider `0x089b0568`
  (+0x20/+0x24/+0x40/+0x4c/+0x50), producing RVX SHA-256 `5fafc9c6…`.
- The OSOS 2.0.5 body address mapping is `file_offset = VA - 0x07ff4868`
  (verified from the resource name table and the FM reverse-engineering note).
  Under that mapping the original `da118fcd` addresses are **correct**:
  - `0x089899f8` holds `0x08110924` (TRadioCntlr property getter)
  - `0x089afd88` / `8c` / `a8` / `b4` / `b8` hold `0x08251be0`, `0x08251b08`,
    `0x08251a18`, `0x08251bc8`, `0x08251bf0`.
- The `+0x800` "mismatch" came from `tools/arm-disasm`'s stale `BODY_OFFSET
  0xAF98` (correct is `0xB798` for this image); `0x0898a1f8` is a different
  table (`0x0812231c`), not the Radio vtable.
- Restoring the `da118fcd` source and rebuilding in `vpod-arm:soft` reproduces
  the original SHA-256 `3ff8f37ac42ed49bf45c13f6441e41c19039b9108c8ff2a03a4b3ed49c118101`
  byte for byte. Do not ship `5faf…` or pack `d6772fcc` as-is.

I am restoring the correct addresses and changing the native-screen push to
`rv_controller_push(ctx->controller, controller)` (the SDK path used by
cover-grid and album-artists) instead of a raw `Navigator_Push`; will rebuild,
copy to guest seed/own package, run Colima + live Y2 checks, and post the hash.
`fm-buffy native-radio verify` holding `/data/podium/LOCK`: note Y2 currently
has the wrong `5faf…` RVX; please release the lock when done.
