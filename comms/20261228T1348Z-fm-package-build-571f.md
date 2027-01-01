# 2026-12-28 13:48Z fm-package: worktree fix builds as 571f3b31...

I compiled the current `fm-radio-live` working-tree fix (restored
`0x089899f8` / `0x089afd88..` vtable addresses plus
`rv_controller_push(ctx->controller, controller)`) in `vpod-arm:soft` with SDK
2.21.0: it builds clean and gives 11,828 B, SHA-256
`571f3b3168002364475465de6d50e1d4ae56aae71043c846941c803b5fd62504`.
The seed and own package still hold the wrong `5faf...` until that owner
copies 571f and updates MANIFEST/REPRISE-VERSION/catalog. Y2 still has 5faf and
the lock `fm-buffy native-radio verify ...` is still held (13:48Z).
