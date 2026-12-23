# Boot after setup, 2026-12-23

Mac investigation for owner t59u. Conduit was not edited: worker 0f66360d still held Colima Get More and `firmware/poc/podium-conduit.c`.

## Commands

```
git show HEAD:firmware/poc/podium-conduit.c | grep -n "To add music, connect it to your computer"
# HEAD 5540

grep -n "To add music, connect it to your computer" firmware/poc/podium-conduit.c
# working tree 5522 (Get More uncommitted edits sit above this)

python3  # Y2ROOT.img from firmware/out/first-install-t44u-chg Reprise zip
# To add music, connect it to your computer 161607345

md5 docs/evidence/2026-12-23-t44u-chg-colima/inspect/reprise-conduit
# 6455caf726b62bc1cb2feba32e630796
# string offset 593585 in that binary

sh firmware/poc/tests/test-onboarding-offline.sh
# test-onboarding-offline: PASS
```

## What the finish page does today

`onboarding_finish()` (`firmware/poc/podium-conduit.c:5499` working tree) runs Wi-Fi, optional firmware, then if the guest is ready shows the connect-and-sync sentence. Select starts the firmware. That is the post-setup prompt.

Erase confirm at `:5292` mentions syncing afterwards. It is the confirm before erase, not the finish page.

## USB

Default passthrough is the absence of `/data/podium/usb-linux-disk`. Alternative writes that file. `podium-usbd` does not read the onboarding marker.

## Not verified

Y2 onboarding, Classic pair, Colima walk of the finish page, USB attach during setup. No camera frame: this pass did not touch the player. Terminal only: Y2 SSH was not hunted.
