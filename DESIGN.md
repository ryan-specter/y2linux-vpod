# Design: Podium home screen

The Y2's own screens (the home screen, the Linux radio menus) look like part
of the iPod: an iPod-style menu, owned by no system and carrying no Apple
logos or assets. Source: firmware/poc/podium-conduit.c ("Home screen").

## World

Light ground, dark ink, one saturated colour: the selection bar. A handheld
used indoors and out, in daylight and at night; the iPod's own menus are
light, and owners switching in and out of retailOS should not feel a change
of world.

| Token | Value | Use |
|---|---|---|
| ground | #F4F5F7 | screen |
| ink | #16181C | row labels, headings |
| ink-soft | #5D636C | values, help text, notes |
| ink-off | #A3A8B0 | rows that cannot be chosen now |
| title bar | #F1F2F4 to #D6D9DE, rule #9EA3AA | title bar gradient |
| selection | #4C95FF to #1764DC, text #FFFFFF | the selected row |
| strip | #E6E8EB | auto-start countdown strip |

## Type

Source Sans 3 (OFL), rasterised at build time by firmware/poc/make-ui-font.py
into anti-aliased tables (podium-ui-font.h): title 21 px bold, rows 25 px
semibold, small 18 px medium. Proportional, mixed case.

## Layout (480x360)

Title bar 40 px (title centred, battery at right). Rows 42 px, full width,
18 px text inset. Values right-aligned in the small size; rows that open a
screen end in a drawn chevron. A list longer than the screen scrolls with
the selection and fades at its foot. The countdown strip (34 px) sits at the
bottom with a 3 px time-left line.

## States

Selected (blue bar), unavailable (ink-off, "Not yet", choosing explains
why), note (small, never selectable), countdown, message page (wrapped text,
"Menu: back").
