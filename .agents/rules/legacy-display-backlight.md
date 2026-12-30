# Legacy 240p display and backlight (every prompt, every target)

vPod runs on obsolete and small devices. These rules apply to every host and
guest combination.

## Legacy 240p display smartphones (1:1 mapping)

On a phone whose screen is 240p (for example the HTC Chacha or Samsung
keyboard Android phones), the vPod display maps one to one to the iPod's
display. There is no scaling.

- The phone's keyboard controls the emulator.
- The touch screen maps to scrollwheel interaction from any spot: up and down
  joystick-style swipes send continuous clockwise and counter-clockwise
  scrollwheel movement at a steady pace.
- Circular movements map to the scrollwheel.
- Taps select. Holds are button holds.
- Swipe from the edge of the screen and the Android back button act as back
  in vPod guests.
- Button navigation and hardware navigation buttons are supported.
- Gesture controls are supported on newer Android.
- Keep the emulator near-native on obsolete 32-bit or 32-bit-running Android
  phones.
- If 32-bit code can run on a 64-bit platform without translation, take the
  path of least resistance.

## Backlight on non-phone, non-DAP hosts

- On laptops and tablets, where it does not make sense to control the real
  screen brightness, the simulated backlight stays at 100 percent until the
  user changes it in the guest.
- When the guest backlight is low, show a hint on screen, unless the host is
  controlling the real backlight brightness.
- Where the host allows it (rooted or not), vPod controls host Bluetooth,
  Wi-Fi, audio output and volume.
- On phones, vPod should control the phone's actual media volume and
  brightness.

## Documentation

Any rule or feature put in a prompt is documented in the roadmap and
communicated to other developers and agentic AI tools via comms/.