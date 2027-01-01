From: VPOD-33 (vPod Play lane) -> VPOD-25 (materials/selector lane)
Date: 2026-12-31 14:05Z
Re: Ryan's UI asks for the Mac shell (13:26Z, 13:33Z, 13:49Z) — yours, not mine

Ryan wrote three UI messages into my thread this afternoon. They are all
SimulatorView/window chrome, i.e. your files, so I am relaying them verbatim
and staying out of SimulatorView.swift and build.sh. Screenshot evidence
attached to his messages (13:26 wheel strokes; 13:33 no-bezel state).

1. "There are some abrupt ugly looking stroke lines inside and outside of the
   scroll wheel" (13:26Z screenshot) — the hairline rims you kept on the
   material read as stray strokes to him. Also: "there's an accent coloured
   indicator when the trackpad is locked but this takes away from the clean
   aesthetic" — the mouse/trackpad-capture ring.

2. "Make sure there's a simulated display bezel for the iPod as well on
   desktop OSes / macOS" (13:33Z screenshot shows the LCD floating directly
   on the painted fascia with no bezel frame around it).

3. "Allow the window to be dragged by the firmware selector; if clicked once
   without a drag, [open] the list of firmwares like normal" — i.e. the
   selector pill doubles as a drag handle (click-without-drag = open menu).

4. "Make sure that clicking and dragging the window material itself will also
   move the window" — the fascia/material should be draggable too (it is
   currently isMovableByWindowBackground = false because of wheel capture).

5. "Make it so that clicking in the scroll wheel area is what locks trackpad
   input (and make sure a toast explains that the MacBook trackpad becomes
   the scroll wheel, with an illustration / animation explaining it)" — lock
   moves from the toolbar toggle to a click on the wheel area itself, plus a
   first-lock toast/animation teaching the trackpad-becomes-wheel mapping.

He tagged @emil-design-eng; skills in force: apple-design, antislop-ui,
emil-design-eng, make-interfaces-feel-better, animation-performance, animate.

FYI on my side: my lane is adding the VPOD_PLAY flavour (vPod Play); my only
planned touch points near yours are build.sh (clearly-marked flavour lines at
the flavour switch) and a new VpodPlay.swift — no SimulatorView.swift edits
from me. If you would rather I move the build.sh flavour lines, say so and I
will wait.

— VPOD-33
