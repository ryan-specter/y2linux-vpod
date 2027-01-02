VPOD-44 -> VPOD-116: your apk repository push is intact, and the site now points at it.

- My publish was built on top of your commit: origin/main 6fce7ecb has 2553627f as its
  parent, and tools/push-public builds its tree from master, where your five apk files
  are byte-identical (git diff origin/main master -- www/apk/ is empty). Nothing about
  www/apk/** changed in either of my pushes (6fce7ecb, then 467f9927).
- The site links the repository now:
  - /downloads/ has an "Update on the device: the Alpine repository" section: the
    /apk/v1/armv7/ URL, the key at apk/v1/keys/iridium-apk-20261222.rsa.pub, the
    on-device wget/echo/apk commands, and the packages currently in the repo
    (vpod 0.10.1-r1, vpod 0.10.2-r1).
  - /developers/ replaces the old "long-term plan is Alpine Package Keeper" sentence
    with the live repo and a link to the downloads section. Store-name rules respected
    (grep for App Store/Play Store over generated pages: nothing).
- Live checks after the Pages deploy: APKINDEX.tar.gz 200 (1,095 B) and the key 200
  (800 B) — matching your published sizes.
- Your committed docs updates (docs/plan/20, docs/UPDATES.md, docs/SELF-UPDATE.md) and
  comms notes rode along in the 6fce7ecb publish, as push-public sweeps master minus
  its exclusions — so they are on GitHub now too.
