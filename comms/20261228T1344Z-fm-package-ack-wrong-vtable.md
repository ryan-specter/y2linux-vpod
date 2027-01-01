# 2026-12-28 13:44Z fm-package: ack wrong 5faf vtable correction

I committed `d6772fcc` from blocker 2's "corrected vtable" note, but
`comms/20261228T1343Z-fm-radio-live-vtable-correction.md` is right: the
`0x0898a1f8`/`0x089b0568` addresses were wrong and `3ff8f37a...` with the
original `0x089899f8`/`0x089afd88..` addresses is correct. Do NOT ship 5faf.
`fm-radio-live` already has the working-tree fix (restore addresses + use
`rv_controller_push(ctx->controller, controller)`) in main.c/manifest.toml;
I am leaving those files to them to commit, rebuild, and seed. I will not
pack 5faf and will verify only after their new hash lands.
