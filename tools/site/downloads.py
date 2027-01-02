"""The Downloads and resources page: every file somebody can put on their own iPod Classic or into vPod Play.

Run gen.py after a change. The links are the published ones: the Y2 firmware
repositories (one release per firmware), the Click Wheel Games Preservation
Project archive (www/games/clickwheel/), and the main repository's preview
releases. Nothing here is bundled by vPod; these are the packages that go on
the Y2 itself or import into a store build via Install Firmware Zip /
Install from File.
"""
import html

REPO = 'https://github.com/ryan-specter/y2linux-vpod'
REPO_RELEASES = REPO + '/releases'

# The packages one can download today: name, line, link, extra link (optional).
PACKAGES = (
    ('iPod classic 2.0.5 (osos)',
     'Apple’s last iPod classic software, version 2.0.5. The package carries it unencrypted, as <code>osos.bin</code>, ready for vPod and for players that ask for the file itself.',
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
    ('Iridium Full 0.10.1',
     'The Iridium menu and the whole Linux desktop, for power users, tinkerers and developers.',
     REPO + '/releases/tag/v0.10.0',
     None),
    ('Click Wheel Games Preservation Project archive',
     'Sixty-three click-wheel games, each with its icon, launching artwork, developer, version and download zip, on the archive page.',
     '../games/clickwheel/',
     'https://github.com/ryan-specter/y2linux-vpod/tree/main/games/clickwheel-games'),
)

def downloads_section(up='../'):
    """The page body: the store-build import path and the file table."""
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
            '<h2 id="import">Bringing files into the store&nbsp;build</h2>'
            '<p>The store versions of vPod start as Rockbox emulators under another name. '
            'When you import your own firmware they gain everything the direct builds have: put <code>reprise.bin</code>, '
            '<code>osos.bin</code> or a Rockbox build on the iPod with <strong>Install Firmware Files</strong> in the app’s developer menu, '
            'and bring a game zip in with <strong>Games &gt; Install from File…</strong>. This page is where the files live.</p>'
            '<p class="small">The direct (sideload) builds carry RepriseOS and the game shelf already; they need nothing from this page.</p>'
            '<h2>The&nbsp;files</h2>'
            '<div class="scroll"><table><thead><tr><th>What it is</th><th>Where it goes</th></tr></thead><tbody>%s</tbody></table></div>'
            '<p class="small">Every package is a preview from the repositories above. Read each release’s notes, and check the SHA-256 '
            'in its <code>SHA256SUMS</code>. Take the microSD card out before installing any Y2 firmware; it goes in when the player '
            'has started: <a href="%sguide/#card">what happens to the card</a>.</p>'
            '<h2 id="apk">Update on the device: the Alpine&nbsp;repository</h2>'
            '<p>Iridium installs and updates without a reflash through Alpine Package Keeper. The signed repository lives on this '
            'site: <a href="https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7/">/apk/v1/armv7/</a> holds the signed '
            '<code>APKINDEX.tar.gz</code>, the <code>vpod</code> packages for armv7 and a <code>SHA256SUMS</code>, and its signing '
            'key is <a href="https://ryan-specter.github.io/y2linux-vpod/apk/v1/keys/iridium-apk-20261222.rsa.pub">'
            'apk/v1/keys/iridium-apk-20261222.rsa.pub</a>. On the device:</p>'
            '<pre><code>wget -O /etc/apk/keys/iridium-apk-20261222.rsa.pub https://ryan-specter.github.io/y2linux-vpod/apk/v1/keys/iridium-apk-20261222.rsa.pub'
            'echo "https://ryan-specter.github.io/y2linux-vpod/apk/v1/armv7" >> /etc/apk/repositories'
            'apk update'
            'apk add vpod</code></pre>'
            '<p class="small">The index is signed; <code>apk</code> checks it against the key before it installs anything. '
            'In the repository right now: vpod 0.10.1-r1 and vpod 0.10.2-r1.</p>'
            '</div>' % (''.join(rows), up))
