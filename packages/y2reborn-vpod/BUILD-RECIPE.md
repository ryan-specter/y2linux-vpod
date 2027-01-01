# Build recipe — vPod for Y2Reborn / Y2Linux

Rebuilds the installable app in `Apps/vpod/` from the main vPod tree. The
runner and tools are the shared ARMv7 build every target uses; the Y2Reborn
app scripts come from the `platform/y2reborn-sdk` branch.

About 300 MB of scratch and a working Docker are enough; the firmware
payloads come from the tree and the build cache.

```sh
# 0) the tree to build from (the integration tree, which carries the newest
#    shared runner; check the tip recorded in BUILD-PROVENANCE.md)
git clone https://github.com/ryan-specter/y2linux-vpod.git
cd y2linux-vpod

# 1) the ARMv7 build (the runner, the library builder, the whole tool set)
#    In Docker with a cross compiler: the vpod-arm image or any Debian with
#    gcc-arm-linux-gnueabihf installed.
docker run --rm -v "$PWD":/src -w /src -e CROSS=arm-linux-gnueabihf- \
    vpod-arm:latest sh /src/tools/build-poc.sh
#    runner at firmware/.cache/poc/runner-y2,
#    library builder at firmware/poc/podium-library.

# 2) the Y2Reborn app scripts (launcher, USB hook, event mapper, self-tests)
#    from the platform/y2reborn-sdk branch, at the commit BUILD-PROVENANCE.md
#    names:
git archive <sdk-tip> platform/y2reborn-sdk | tar -x -C /tmp/sdk

# 3) assemble the app folder as in this package (see README "Contents"),
#    then run the two checks that gate it:
python3 tools/check-bundle.py --target y2reborn-sdk --variant direct \
    --path packages/y2reborn-vpod
sh /tmp/sdk/platform/y2reborn-sdk/test-y2reborn-sdk.sh
sh /tmp/sdk/platform/y2reborn-sdk/test-y2reborn-wheel.sh

# 4) the payload bodies, if the cache is empty (the flavours' fetch tool pins
#    the newest Y2Linux release and verifies every hash):
tools/fetch-first-install-inputs baseline-376 firmware/.cache/ci-inputs
#    reprise.bin / osos.bin / extensions live in the tree at
#    firmware/guest/classic-2.0.5/; rockbox.bin, rockpod.bin and podbox.bin
#    come from firmware/.cache/rockbox/ and the ci-inputs zips; the homebrew
#    games are games/reprise/*.zip.

# 5) record it: SHA256SUMS at the package root, then the provenance file.
```

Upstream SDK facts the manifest depends on (checked 2027-01-01 at upstream
main): one app is one folder with `manifest.json` (`schema: 1`, `exec` inside
the folder, `permissions` list); a full-access app runs as root and is never
in the store; an install is at most 128 MB and 2 000 files. If the upstream
schema grows a storage-write permission for sandboxed apps, Phase B replaces
the full-access role with the sandboxed one (docs/plan/24-y2reborn-vpod-integration.md).
