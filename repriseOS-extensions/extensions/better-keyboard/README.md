# Better Keyboard

Better Keyboard adds the missing numbers and symbols to the keyboard used for Music search on iPod classic, making it faster than ever to find Toots and the Maytals' "54-46 Was My Number".

It is a RepriseOS extension. It gives the iPod's own keyboard in Music search and other pages the digits and signs they lack, without replacing the keyboard: the wheel, the lens, the type and the theme's colours stay the iPod's own.

## Use

- Turn the wheel to choose a character and press Center to type it.
- Play/Pause changes between letters and numbers with signs.
- Next types a space.
- Previous deletes; hold it to delete everything.
- Menu closes the keyboard.

## Install

Install Better Keyboard from the RepriseOS extension catalog, or copy
`better-keyboard.rvx` to `/Reprise/Extensions` on the iPod and restart RepriseOS.

## Build

You need the RepriseOS RVX SDK and an ARM cross compiler. With `SDK` pointing at
the unpacked SDK:

```sh
make SDK=/path/to/repriseos-rvx-sdk
```

The extension is built as `build/better-keyboard.rvx`. The source of the
extension lives in this repository; the release asset `better-keyboard.rvx`
is built from the tagged commit.

## Author

Ryan Specter. Better Keyboard and the other RepriseOS extensions made by
Iridium and vPod are credited to Ryan Specter.

## License

GPL-3.0-only. See `LICENSE` and `NOTICE`.
