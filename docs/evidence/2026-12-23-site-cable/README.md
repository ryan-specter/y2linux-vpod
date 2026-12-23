# The website's cable, 23 December 2026

The cable on the home page now has a USB-C plug at both ends: one in the player, one at the computer.
It is drawn as a round cable (four strokes on one line, dark at the edge, light in the middle).

- `home-1280.jpg`: window 1280 px wide. The cable leaves the plug and goes on in the next scene.
- `home-390.jpg`: the same on a telephone's width.

At 1024 px the player used to cover the end of "It thinks it's an iPod" and of the sentence below.
Measured in the built-in browser after the change: words end at 518 px, the player starts at 558 px
(1024 px window); 745 px and 785 px (1280 px window). No sideways scrolling at 1024 and 390 px.

## One piece (14:50Z)

The cable used to unroll while the page scrolled, so its end always looked cut off. That effect is gone:
the cable lies there in one piece. Where one scene's piece ends and the next begins, measured in page
pixels: 0 apart at 390 and 768 px, 0.2 at 1280 px, 1.5 at 1920 px before both plugs were joined by script
(`www/shared/wheel.js`). `middle-1280.jpg` and `middle-390.jpg` show the scenes in between.

Not checked: Safari and Firefox, a screen reader, a real telephone.
