"""The Downloads and resources page: every file somebody can put on their own iPod Classic or into vPod Play.

Run gen.py after a change. The links are the published ones: the Y2 firmware
repositories (main repo releases, one per firmware), the Click Wheel Games
Preservation Project archive (www/games/clickwheel/), and the home page's
preview-release table. Nothing here is bundled by vPod; these are the packages
that go on the Y2 itself or import into the store builds via Install Firmware
Zip / Install from File.
"""
import html
from tools.site.pages import y2, img

REPO = 'https://github.com/ryan-specter/y2linux-vpod'
REPO_RELEASES = REPO + '/releases'

# The packages one can download today: name, line, link, extra link (optional).
PACKAGES = (
    ('iPod classic 2.0.5 (osos)',
     'Apple’s last iPod classic software, version 2.0.5. This package carries it unencrypted, as <code>osos.bin</code>, ready for vPod and for players that ask for the file itself.',
     'https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5',
     None),
    ('RepriseOS 0.5.5',
     'The iPod software continued, with Wi-Fi, Bluetooth, YouTube Music, Folder Sync and Get More on the Y2. Ships as <code>reprise.bin</code> inside the package.',
     'https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5',
     None),
    ('Rockbox 4.0',
     'The most feature-complete and stable Rockbox port for the Y2: folders, FLAC and Ogg, deep settings, themes and films.',
     'https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0',
     None),
    ('PodBox 26.12.19 (Rockbox fork)',
     'A Rockbox fork by Anthony Fletcher with its own layout and changes.',
     'https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19',
     None),
    ('RockPod 5.5 (Rockbox fork)',
     'A Rockbox fork by nuxcodes with another take on the classic.',
     'https://github.com/y1-community/rockpod-vpod/releases/tag/5.5',
     None),
    ('Iridium Full 0.9.0',
     'The Iridium menu and the whole Linux desktop, for power users, tinkerers and developers.',
     REPO + '/releases/tag/0.9.0',
     None),
    ('Click Wheel Games Preservation Project archive',
     'Sixty-three click-wheel games, each with its icon, launching artwork, developer, version and download zip, straight from the game archive.',
     'games/clickwheel/',
     'https://github.com/ryan-specter/y2linux-vpod/tree/main/games/clickwheel-games'),
    ('The game archive, folder in the repository',
     'Every package zip in the repository’s <code>games/clickwheel-games</code> folder, if you would rather download them from the folder itself.',
     'https://github.com/ryan-specter/y2linux-vpod/tree/main/games/clickwheel-games',
     None),
)

def downloads_section(up='../'):
    """The page body: the store-build import path and the file table."""
    rows = []
    for name, line, href, extra in PACKAGES:
        if href.startswith('../'):
            link = href[len('../'):] if up == '../' else href
        else:
            link = href
        bits = '<a href="%s">%s</a>' % (link, name)
        if extra:
            bits += ' · <a href="%s">repository folder</a>' % extra
        rows.append('<tr><th>%s</th><td>%s</td></tr>' % (bits, line))
    return ('<div class="read">'
            '<h2 id="import">Bringing files into the store&nbsp;build</h2>'
            '<p>The store builds of vPod (the Rockbox-named variants on the App Store and Play Store) start as Rockbox emulators. '
            'When you import your own firmware they gain everything the direct builds have: put <code>reprise.bin</code>, '
            '<code>osos.bin</code> or a Rockbox build on the iPod with <strong>Install Firmware Files</strong> in the app’s developer menu, '
            'and bring a game zip in with <strong>Games &gt; Install from File…</strong>. This page is where the files live.</p>'
            '<p class="small">The direct (sideload) builds carry RepriseOS and the game shelf already; they need nothing from this page.</p>'
            '<h2>The&nbsp;files</h2>'
            '<div class="scroll"><table><thead><tr><th>What it is</th><th>Where it goes</th></tr></thead><tbody>%s</tbody></table></div>'
            '<p class="small">Every package is a preview from the repositories above. Read each release’s notes, and keep the SHA-256 '
            'in its <code>SHA256SUMS</code>. Take the microSD card out before installing any Y2 firmware; it goes in when the player '
            'has started: <a href="../guide/#card">what happens to the card</a>.</p>'
            '</div>' % ''.join(rows))

def downloads_lead():
    return y2('wheel/main-0.png', 480, 360, 'The RepriseOS main menu as the guest draws it')
