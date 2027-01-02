"""The Downloads and resources page: every file somebody can put on their own Y2 or open in vPod.

Run gen.py after a change. Links point to the published Y2 firmware releases,
the Click Wheel Games Preservation Project archive (www/games/clickwheel/), and
the main repository's preview releases.
"""
import html

REPO = 'https://github.com/ryan-specter/y2linux-vpod'
REPO_RELEASES = REPO + '/releases'

# The packages one can download today: name, line, link, extra link (optional).
PACKAGES = (
    ('iPod classic 2.0.5',
     'The original iPod classic software, version 2.0.5, ready to open in vPod or install on a Y2.',
     'https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5',
     None),
    ('RepriseOS 0.5.5',
     'The iPod software continued, with Wi-Fi, Bluetooth, YouTube Music, Folder Sync and Get More.',
     'https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5',
     None),
    ('Rockbox 4.0',
     'Stable Rockbox for the Y2: folders, FLAC, Ogg, themes and films.',
     'https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0',
     None),
    ('PodBox 26.12.19 (Rockbox fork)',
     'A Rockbox fork by Anthony Fletcher with its own layout.',
     'https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19',
     None),
    ('RockPod 5.5 (Rockbox fork)',
     'A Rockbox fork by nuxcodes with another take on the classic.',
     'https://github.com/y1-community/rockpod-vpod/releases/tag/5.5',
     None),
    ('Iridium Full 0.10.1',
     'The Iridium menu plus a full Linux desktop, for tinkerers and developers.',
     REPO + '/releases/tag/v0.10.0',
     None),
    ('Click Wheel Games Preservation Project archive',
     'Sixty-three click-wheel games with icons, artwork, developer info and download zips.',
     '../games/clickwheel/',
     'https://github.com/ryan-specter/y2linux-vpod/tree/main/games/clickwheel-games'),
)

def downloads_section(up='../'):
    """The page body: plain-English resource links without technical setup commands."""
    rows = []
    for name, line, href, extra in PACKAGES:
        if href.startswith('../'):
            link = up + href[3:]
        else:
            link = href
        bits = '<a href="%s">%s</a>' % (link, name)
        if extra:
            bits += ' · <a href="%s">repository folder</a>' % extra
        rows.append('<tr><th>%s</th><td>%s</td></tr>' % (bits, line))
    return ('<div class="read">'
            '<h2 id="import">Firmware and game&nbsp;files</h2>'
            '<p>If vPod asks for a firmware file or a game zip, download it here and open it in the app. '
            'For firmware files, use <strong>Install Firmware Files</strong>. '
            'For games, use <strong>Games &gt; Install from File…</strong>.</p>'
            '<h2>The&nbsp;files</h2>'
            '<div class="scroll"><table><thead><tr><th>What it is</th><th>What you get</th></tr></thead><tbody>%s</tbody></table></div>'
            '<p class="small">Every download is a preview release. Copy your files off your microSD card first and take the card out before installing Y2 firmware: '
            '<a href="%sguide/#card">what happens to the card</a>.</p>'
            '<h2 id="apk">On-device&nbsp;updates</h2>'
            '<p>Iridium updates itself automatically over Wi-Fi. '
            'Developers who want the signed Alpine package feed can find the commands in <a href="%sdevelopers/#apk">For developers</a>.</p>'
            '</div>' % (''.join(rows), up, up))
