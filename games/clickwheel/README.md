# Decrypted click-wheel game payloads

These are the plain ARM executables from a user-owned decrypted click-wheel
game library. They are the payloads a synced iTunes game needs after its
FairPlay wrapper is removed. Art, audio, video and other resources are not
included; the broker keeps the copy already in the synced bundle.

`catalog.tsv` maps a game GUID and executable path to its SHA-256. One game is
added per commit so a bad or unsupported payload can be reverted alone.

The broker matches an installed game by the GUID in its `Manifest.plist`,
backs up the encrypted executable and `.sinf`, then replaces the executable
with the verified payload from this catalog. Use these files only with games
you own.
