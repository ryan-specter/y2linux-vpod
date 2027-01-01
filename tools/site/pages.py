"""The words and pictures of every page except the home page (home.html). Run gen.py after a change."""
import os
import html
DOC = 'https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/'
# Where the experimental builds live. Change these in one place.
RELEASE_URL = 'https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0'
RELEASE_FILE = 'https://github.com/ryan-specter/y2linux-vpod/releases/download/0.9.0/'
GET_BUILDS = (
    ('macos', 'macOS', RELEASE_FILE + 'vPod-macOS-universal-0.10.0.dmg'),
    ('windows', 'Windows', RELEASE_FILE + 'vPod-windows-x64-0.10.0-test.1.zip'),
    ('linux', 'Linux', RELEASE_FILE + 'vPod-linux-x64-0.10.0-test.1.tar.gz'),
    ('android', 'Android', RELEASE_FILE + 'vPod-Android-0.10.0.apk'),
)
# "Use On Web": the public browser port, once the web build has a page here (for example https://ryan-specter.github.io/y2linux-vpod/vpod/web/). Empty keeps the button as soon.
WEB_PORT_URL = ''

def get_buttons():
    """The download row: Get it for the visitor's platform (www/shared/get.js swaps it), Download Preview, Use On Web."""
    builds = ''.join(' data-%s="%s"' % (key, html.escape(url, quote=True)) for key, name, url in GET_BUILDS)
    web = ('<a class="go alt" href="%s">Use On Web</a>' % html.escape(WEB_PORT_URL, quote=True)) if WEB_PORT_URL else '<span class="go soon">Use On Web (soon)</span>'
    return '<p class="get-row"><a class="go get" href="%s" data-get%s>Get it</a> <a class="go alt" href="%s">Download Preview</a> %s</p>' % (RELEASE_URL, builds, RELEASE_URL, web)

def duo(src, w, h, alt, cap='', up='../../assets/'):
    """The iPhone Duo, open in its book pose, around an app picture. The frame follows the published sizes: 164.6 x 117.8 mm open, 3.45 mm of bezel around the 7.6 inch inner display."""
    return ('<figure class="duo"><div class="duo-device"><div class="duo-glass"><img src="%s%s" width="%d" height="%d" fetchpriority="high" alt="%s">'
            '<span class="duo-cam" aria-hidden="true"></span><span class="duo-crease" aria-hidden="true"></span></div></div>%s</figure>') % (up, src, w, h, alt, '<figcaption>%s</figcaption>' % cap if cap else '')

def duo_stage(y2_pic, duo_pic, cap):
    """The Y2 hero with the iPhone Duo beside it, showing the same vPod screen."""
    return '<div class="duo-stage"><div class="duo-pair">%s%s</div><p class="duo-cap">%s</p></div>' % (y2_pic, duo_pic, cap)
def img(src, w, h, alt, up='../assets/', cap='', cls='frame', lazy=True):
    return '<figure class="%s"><img src="%s%s" width="%d" height="%d"%s alt="%s">%s</figure>' % (cls, up, src, w, h, ' loading="lazy"' if lazy else ' fetchpriority="high"', alt, '<figcaption>%s</figcaption>' % cap if cap else '')
def y2(src, w, h, alt, up='../assets/'):
    """The silver player with one captured picture on its screen."""
    return ('<div class="player"><img class="y2" src="%sy2.webp" srcset="%sy2-611.webp 611w, %sy2.webp 1222w" sizes="(min-width: 56rem) 40rem, 84vw" width="1222" height="1979" fetchpriority="high" alt="">'
            '<div class="screen"><img src="%s%s" width="%d" height="%d" alt="%s"></div></div>' % (up, up, up, up, src, w, h, alt))
def lead(h1, big, pic, cls='left', side='right', go=''):
    return '<section class="poster lead"><div class="in"><div class="%s"><h1>%s</h1><p class="big">%s</p>%s</div><div class="%s">%s</div></div></section>' % (cls, h1, big, go, side, pic)
def scene(colour, inner, only=''):
    """One poster. `only` is 'ipod' or 'rockbox' when it belongs to one kind of firmware: www/shared/route.js hides the other."""
    return '<section class="poster" data-poster="%s"%s><div class="in">%s</div></section>' % (colour, ' data-for="%s"' % only if only else '', inner)
def day(name, colour, h2, story, path, pic='', kind='', side='right', only=''):
    """One day of the week: what happens, and the buttons that make it happen."""
    steps = '<ol class="path" aria-label="What to press">%s</ol>' % ''.join('<li>%s</li>' % i for i in path)
    return '<section class="poster %s" id="%s" data-poster="%s"%s><div class="in"><div class="left"><h2>%s</h2><p class="big">%s</p>%s</div>%s</div></section>' % (kind, name, colour, ' data-for="%s"' % only if only else '', h2, story, steps, '<div class="%s">%s</div>' % (side, pic) if pic else '')
def strip(items, up='../assets/'): return '<ul class="strip">%s</ul>' % ''.join('<li>%s</li>' % img(i[0], i[1], i[2], i[3], up=up, cap=i[4]) for i in items)
def lock_pic(name, fallback, alt, cap='', up='../../assets/'):
    """A lock or screen light picture: the new screen in guide/ when it is there, else an existing picture."""
    f = 'guide/' + name if os.path.exists(os.path.join(OUT, 'assets/guide', name)) else fallback
    return img(f, 480, 360, alt, up=up, cap=cap)
def onward(colour, href, small, big, up='../'):
    target = href if href.startswith(('http://', 'https://', '../', './')) else up + href
    return '<a class="onward" data-poster="%s" href="%s"><span>%s</span><strong>%s</strong></a>' % (colour, target, small, big)
STATE = {r['feature']: r['state'] for r in progress.load()}
def works(feature):
    """Whether progress.tsv says that this feature works on the Y2. A renamed row stops the build here: then look at the text that asks for it, too."""
    return STATE[feature] == 'Works on the Y2'
def warn(feature, text, up='../'):
    """A known problem, told where the reader is about to run into it. It goes by itself when the tracker says that the feature works."""
    return '' if works(feature) else '<div class="aside"><p>%s <a href="%sprogress/#limits">Known problems</a> says when it is repaired.</p></div>' % (text, up)
def usb_slow(up='../'):
    """A pointer to Alternative USB mode for slow Default transfers: sync, guides, landers, /get/ and help pages."""
    return ('<div class="aside usb-help"><p><strong>Slow transfers with the Default USB setting?</strong> '
            'Switch to <strong>Alternative USB mode</strong>: hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back</strong> + <strong>Select/OK</strong> if opted out in <strong>Advanced</strong>), choose <strong>USB</strong>, then <strong>Alternative</strong>. '
            '<a href="%stroubleshooting/usb/">How to switch, and what to expect</a>.</p></div>' % up)
PREVIEW_LINKS = (
    '<a href="https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19">PodBox</a>, '
    '<a href="https://github.com/y1-community/rockpod-vpod/releases/tag/5.5">RockPod</a>, '
    '<a href="https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5">iPod classic</a> and '
    '<a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full</a>'
)

# --- The choice of firmware ---
# In the order in which the site offers them. The slug is the value of ?firmware= in an address, the folder of the
# guide, and a word www/shared/route.js knows. docs/WEBSITE.md and /developers/ describe the addresses.
ROUTES = (
    ('repriseos', 'RepriseOS', 'The iPod, continued.', ('wheel/c-04.png', 480, 360, 'Cover Flow'), 'pink'),
    ('rockbox', 'Rockbox', 'Your folders, your rules.', ('rockbox-audio.png', 480, 360, 'A song in Rockbox'), 'cyan'),
    ('ipod-classic', 'iPod classic', 'Exactly as you left it.', ('wheel/now-0.png', 480, 360, 'A song on the iPod'), 'lime'),
)
MORE_ROUTES = (('podbox', 'PodBox'), ('rockpod', 'RockPod'), ('iridium', 'Iridium Full'))
QUESTION = 'Which one is on your&nbsp;Y2?'
def route(page_kind, own=''):
    """What route.js has to know: a page of the guide or one with parts for several firmwares, and the firmware it is about."""
    return ' data-page="%s"%s' % (page_kind, ' data-own="%s"' % own if own else '')
def pick(own, to, up='../assets/'):
    """The question, small enough to stay on top of a page. `own` is the chosen one, `to` makes the address for a slug."""
    here = lambda slug: ' aria-current="page"' if slug == own else ''
    big = ''.join('<li><a href="%s" data-firmware="%s"%s><img src="%s%s" width="%d" height="%d" alt="%s"><span>%s</span></a></li>' % ((to(s), s, here(s), up) + pic + (name,)) for s, name, line, pic, colour in ROUTES)
    small = ''.join('<li><a href="%s" data-firmware="%s"%s>%s</a></li>' % (to(s), s, here(s), name) for s, name in MORE_ROUTES)
    return '<nav class="which" aria-labelledby="pick"><h2 id="pick">%s</h2><ul>%s</ul><ul class="also">%s</ul><p class="quiet" role="status"></p></nav>' % (QUESTION, big, small)
def pick_wall(to, up='../assets/'):
    """The same question as big as a wall, for the page where everybody chooses. The question itself stands above it."""
    big = ''.join('<a href="%s" data-firmware="%s" data-poster="%s"><div><h3>%s</h3><p>%s</p></div>%s</a>' % (to(s), s, colour, name, line, y2(*pic, up=up)) for s, name, line, pic, colour in ROUTES)
    small = ''.join('<li><a href="%s" data-firmware="%s">%s</a></li>' % (to(s), s, name) for s, name in MORE_ROUTES)
    return '<nav aria-labelledby="pick"><div class="wall three">%s</div><div class="poster also" data-poster="night"><div class="in"><p class="left">Or one of these?</p><ul class="hosts right">%s</ul></div></div></nav>' % (big, small)
def guide_lead(slug, name, line, src, w, h, alt):
    """The first screen of a guide: the firmware, the choice, and a greeting for somebody who has just installed it (?installed=1)."""
    return lead('<span class="before">Getting started with %s.</span><span class="after">%s is on your&nbsp;Y2.</span>' % (name.replace(' ', '&nbsp;'), name),
                '<span class="before">%s</span><span class="after">Well done, that was the hard part. Now its memory card, a few questions, and the first song.</span>' % line,
                y2(src, w, h, alt, '../../assets/'), go=pick(slug, lambda s: '../%s/' % s, '../../assets/'))
def hold_lock_rockbox():
    """Hold, the padlock and the screen light in Rockbox, PodBox and RockPod (they share the buttons and settings)."""
    return '''<h2 id="hold">Hold, the lock icon and the screen light</h2>
<p>To switch the Y2 on from off, hold <strong>Power</strong> for about 1.5 seconds. A shorter press does nothing.</p>
<p>The Y2 has no separate Hold switch. A short press of <strong>Power</strong> turns Hold on or off on a lit screen. While Hold is on, the wheel and front buttons are ignored (pocket-safe), while holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top (if you opted out, <strong>Menu/Back + Select/OK</strong> stays ignored while Hold is on). Music keeps playing. Rockbox shows a padlock in the theme’s status area on the Now Playing screen while Hold is on: a small gold padlock in Rockbox’s usual theme, and other themes draw their own. Press Power again to unlock. On a dark screen, Power only wakes the screen and lights it. If Hold was on, the padlock is there when it lights: press Power again while it is lit to unlock. Hold Power for about 10 seconds to restart the Y2.</p>''' + lock_pic('lock-rockbox-lockicon.png', 'rockbox-audio.png', 'Rockbox Now Playing with the gold padlock in the status bar while Hold is on', 'The gold padlock shows that Hold is on.') + '''
<p><strong>The screen light.</strong> It goes off after the time in Rockbox’s settings. Open <strong>Settings &gt; General Settings &gt; Display &gt; LCD Settings</strong>. There, <strong>Backlight</strong> sets the time (Never, Always or 1 to 90 seconds; a new install starts at 5 seconds and the player keeps what you chose), <strong>Brightness</strong> sets the light level, and the rows <strong>Backlight (While Plugged In)</strong> and <strong>Backlight on Hold</strong> change what happens on a charger or with Hold on. PodBox and RockPod are Rockbox forks; if a row sits under another heading there, look in its Settings for Display or LCD Settings. Rockbox has no combination lock: Hold is its lock.</p>''' + lock_pic('lock-rockbox-backlight.png', 'rockbox-audio.png', 'Rockbox LCD Settings > Backlight with Never, Always and the seconds choices', 'Backlight time in Rockbox.') + lock_pic('lock-rockbox-lcd-settings.png', 'rockbox-audio.png', 'Rockbox LCD Settings with Backlight, Backlight (While Plugged In), Backlight on Hold and Brightness', 'LCD Settings in Rockbox.')

def rockbox_music(up):
    """How songs get onto Rockbox and its forks: for the guide and for the page about music."""
    return '''
<p><strong>Rockbox treats the Y2 like a USB drive.</strong> Plug the player into your computer with the cable. It appears in Finder on a Mac, File Explorer on Windows, or your file manager on Linux, the same way a USB stick or any other MP3 player does. There is no library to import and no iTunes to install.</p>
<p>Open the drive and copy your music folders onto it. Sort them the way you like: by artist, by album, or in one big folder. When the copy finishes, eject the drive on your computer and unplug the cable. In Rockbox, open Files, walk to your folder and press Select/OK to play a song.</p>
<p>If the copy feels slow in Default USB mode, or the computer does not show the player, the <a href="%stroubleshooting/">troubleshooting pages</a> list what to try, including <a href="%stroubleshooting/usb/">Alternative USB mode</a>.</p>''' % (up, up)

# The set-up program follows the same numbers: firmware/poc/podium-conduit.c, system_min_mb().
CARD_SIZES = 'The Linux part takes at least 2 GB on cards up to 32 GB, 4 GB on cards above 32 GB, and 8 GB on cards above 100 GB, and never more than half of the card.'
def card_picture(what):
    """A microSD card cut in two, each part with its words beside it. `what` names what the Linux part holds."""
    return ('<figure class="halves"><div class="half mine"><i></i><p><strong>Your iPod.</strong> Music, films, photos and games.</p></div>'
            '<div class="half linux"><i></i><p><strong>The player’s Linux.</strong> %s, and room for more.</p></div></figure>' % what)
def card_out(firmware, up):
    """The first step of every guide: the card is out while the player is written."""
    return ('<div class="before"><h2 id="install">Take the card out, then install</h2><p>Take the microSD card out of the Y2. Install %s as <a href="%sget/#updater">How to get it</a> shows, and wait until the player has started.</p></div>' % (firmware, up))
def card_in(goes_with, split=False):
    """The second step of every guide: what happens to the card, and then the card goes in. Only the Iridium Full guide explains the share; a single-firmware package gives Linux only its minimum, so the default leaves the share out."""
    if split:
        return ('<h2 id="card">Read this, then put the card in</h2><p>The player has started and asks for its card. <strong>A new card is erased first</strong>, so copy everything you want to keep off it. Then the player divides it in two.</p>'
                + card_picture('The programs behind ' + goes_with) +
                '<p>The iPod can’t run those programs itself. The player’s own Linux does it for the iPod, and it needs a place to put them. ' + CARD_SIZES + '</p>'
                '<p>Now push the card in. If it already holds a vPod, nothing is erased and it starts as you left it.</p>')
    return ('<h2 id="card">Read this, then put the card in</h2><p>The player has started and asks for its card. <strong>A new card is erased first</strong>, so copy everything you want to keep off it. The player prepares the card for your iPod by itself: its own Linux system keeps only the small space it needs and the rest goes to your iPod.</p>'
            '<p>Now push the card in. If it already holds a vPod, nothing is erased and it starts as you left it.</p>')
def updater_lander(firmware, colour, repo, tag):
    """The clear install path shown on every iPod classic firmware lander."""
    in_updater = firmware in ('RepriseOS', 'Rockbox')
    if in_updater:
        steps = ('<ol class="steps"><li>Take the microSD card out of the Y2.</li>'
                 '<li>Connect the Y2 to your computer and open <strong>Innioasis Updater CE</strong>.</li>'
                 '<li>Choose <strong>%s</strong> in the firmware list for Y2.</li>'
                 '<li>Click <strong>Install</strong> and leave the cable alone until the player has started.</li>'
                 '<li>Read <a href="../guide/' + firmware.lower() + '/#card">what happens to the card</a>, then put it in.</li>'
                 '<li>Follow the questions on the player: your name, a name for your iPod, then Wi-Fi.</li></ol>')
        actions = ('<p class="updater-actions"><a class="go" href="../get/#updater">Install steps</a> <a class="go" href="%s/releases/tag/%s">Preview release</a> <a class="go" href="../get/#preview">All preview builds</a> <a class="go" href="%s">Discord</a></p>')
        status = ('<p><strong>%s preview release is available for the Innioasis Y2 in Innioasis Updater CE.</strong> '
                  'Preview builds for %s are on GitHub. Firmwares for PodBox, RockPod, iPod classic and Iridium Full will land in Updater CE in the future. '
                  'Report issues by <a href="%s">opening a new issue</a>. %s</p>')
        return scene(colour, '<h2 class="left" id="get-it">Get it in Innioasis&nbsp;Updater.</h2><div class="right big">'
            '<p><strong>This is iPod classic firmware.</strong> %s is made for iPod classic hardware. vPod lets that same firmware run on your Innioasis Y2, and Innioasis Updater CE installs it for you.</p>'
            '<p><strong>The card goes in last.</strong> Take it out before you install, and put it in when the player has started and asks for it. A new card is erased then, so copy your music off it first. A card that already holds a vPod is kept as it is.</p>'
            % firmware + steps % firmware + actions % (repo, tag, DISCORD_HREF)
            + status % (firmware, PREVIEW_LINKS, NEW_ISSUE, DISCORD) + emulator_note() + usb_slow('../') + '</div>')
    steps = ('<p><strong>This preview is on GitHub.</strong> RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE now. '
             '%s is not in Updater CE yet. Download this preview from its release below; more firmwares will land in Updater CE in the future.</p>')
    actions = ('<p class="updater-actions"><a class="go" href="%s/releases/tag/%s">Preview release</a> <a class="go" href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> '
               '<a class="go" href="https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0">Rockbox preview</a> <a class="go" href="../get/#preview">All preview builds</a> <a class="go" href="%s">Discord</a></p>')
    status = ('<p><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE now.</strong> '
              'Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub. More firmwares will land in Updater CE in the future. '
              'Report issues by <a href="%s">opening a new issue</a>. %s</p>')
    return scene(colour, '<h2 class="left" id="get-it">Get this preview.</h2><div class="right big">'
        '<p><strong>This is iPod classic firmware.</strong> %s is made for iPod classic hardware. vPod lets that same firmware run on your Innioasis Y2.</p>'
        '<p><strong>The card goes in last.</strong> Take it out before you install, and put it in when the player has started and asks for it. A new card is erased then, so copy your music off it first. A card that already holds a vPod is kept as it is.</p>'
        % firmware + steps % firmware + actions % (repo, tag, DISCORD_HREF) + status % (NEW_ISSUE, DISCORD) + emulator_note() + usb_slow('../') + '</div>')

# Invite from Ryan Specter, checked 23 December 2026: Discord API guild "Innioasis / Timmkoo mod community".
DISCORD_HREF = 'https://discord.gg/zHrT2zrcek'
NEW_ISSUE = 'https://github.com/ryan-specter/y2linux-vpod/issues/new'
DISCORD = '<strong>Discord:</strong> <a href="%s">Innioasis / Timmkoo mod community</a>.' % DISCORD_HREF

def emulator_note():
    """What runs the firmware, how it is going, and where to ask for help."""
    return ('<div class="aside"><p><strong>You are testing a brand new emulator.</strong> '
            'This is iPod classic firmware throughout, running on vPod, a new iPod classic emulator that is improving regularly. '
            'The software is still in development and can have bugs. '
            'If you need help or run into an issue, <a href="%s">join the Discord</a> and send a message, or '
            '<a href="%s">open an issue on GitHub</a>. Feature requests are welcome too.</p></div>' % (DISCORD_HREF, NEW_ISSUE))
CAPTION_NOTE = '<p class="capture-note">Pictures are upscaled from the Y2’s 320 x 240 screen the way the Y2 scales them. On everyday phones and computers they can look softer than the real screen on a Y2.</p>'
def glyph_key(cls, name):
    """A printed Y2 glyph followed by its name, like key() in guides.py."""
    return '<span class="key"><span aria-hidden="true"><span class="ug ug-%s"></span></span> <kbd>%s</kbd></span>' % (cls, name)
def wheel_map(pic='guide/rb-main.png', alt='The silver Innioasis Y2 showing the Rockbox main menu'):
    """The home-page Y2 front with a firmware screen on it, for the Getting started guides."""
    return ('<figure class="wheelmap">'
            + y2(pic, 480, 360, alt, '../../assets/')
            + '<figcaption>The Y2 front. On the wheel: <kbd>Menu/Back</kbd> at the top, <kbd>Previous</kbd> on the left, <kbd>Next</kbd> on the right, <kbd>Play/Pause</kbd> at the bottom, and <kbd>Select/OK</kbd> in the centre. Turn the wheel to scroll a list or change the volume.</figcaption></figure>')
FREEZE = DOC + 'CODE-FREEZE.md'
PREVIEWS = (
    ('PodBox (fork)', 'A Rockbox fork by Anthony Fletcher, with its own layout and changes.',
     'https://github.com/y1-community/podbox-vpod', '26.12.19'),
    ('RockPod (fork)', 'A Rockbox fork by nuxcodes, with another take on the classic.',
     'https://github.com/y1-community/rockpod-vpod', '5.5'),
    ('RepriseOS (recommended)', 'The iPod software continued, with Wi-Fi, Bluetooth, YouTube Music and Get More on the Y2.',
     'https://github.com/y1-community/repriseos-vpod', '0.5.5'),
    ('Rockbox (recommended)', 'The most feature-complete and stable Rockbox port for the Y2, running the stable iPod Classic Rockbox firmware: folders, FLAC and Ogg, plugins and themes.',
     'https://github.com/ryan-specter/Y2-Rockbox', '4.0'),
    ('iPod classic', 'Apple’s last iPod classic software, version 2.0.5, exactly as it was.',
     'https://github.com/y1-community/ipod-classic-vpod', '2.0.5'),
    ('Iridium Full', 'For power users, tinkerers and developers: Iridium Full with the Linux desktop. For daily listening, choose RepriseOS or Rockbox.',
     'https://github.com/ryan-specter/y2linux-vpod', '0.9.0'),
)
def preview_table():
    """Six preview rows: firmware, one line, the published tag, Report issues."""
    rows = ''.join(
        '<tr><th>%s</th><td>%s</td><td><a href="%s/releases/tag/%s">Preview %s</a></td>'
        '<td><a class="go" href="%s">Report issues</a></td></tr>' % (n, line, repo, tag, tag, NEW_ISSUE)
        for n, line, repo, tag in PREVIEWS)
    return ('<div class="scroll preview wide"><table><thead><tr><th>Firmware</th><th>What it is</th>'
            '<th>Preview</th><th>Issues</th></tr></thead><tbody>%s</tbody></table></div>' % rows)
def preview_notes():
    """Explanation, the preview table, Discord status and freeze link."""
    return ('<p><strong>Choose your iPod Classic firmware.</strong> These are the iPod Classic firmwares available to install on an Innioasis Y2. The project runs the firmware you choose: the one you remember, the community builds that keep it moving, or a Rockbox fork with a different plan. Forks sit at the top; RepriseOS and Rockbox are the recommended picks for most people. Iridium Full waits at the bottom for power users, tinkerers and developers who want the Linux desktop. Every firmware is its own install.</p>'
            '%s'
            '<p><strong>This is a preview.</strong> Most of it works. Some things still go wrong, and <a href="../progress/#limits">Known problems today</a> is a short list of them. Read it before you install.</p>'
            '<p><strong>You are testing a brand new emulator.</strong> This is iPod classic firmware throughout, running on vPod, a new iPod classic emulator that is improving regularly. The software is still in development and can have bugs. If you need help or run into an issue, <a href="%s">join the Discord</a> and send a message, or <a href="%s">report it on GitHub</a>. Feature requests are welcome too.</p>'
            '<p><strong>The Quick Menu works on every firmware.</strong> Hold <strong>Power</strong> for 0.5 s (default on; opt out in <strong>Quick Menu &gt; Advanced &gt; Hold Power for Quick Menu</strong> to restore <strong>Menu/Back + Select/OK</strong>). Bluetooth, Wi-Fi, FM Radio and Audio Output settings are inside. On Rockbox, PodBox and RockPod, the Wi-Fi and Bluetooth add-ons are previews; the Quick Menu still works there.</p>'
            '<p>From 24 December 2026 the preview tree is frozen so people can open pull requests against a known tip. '
            '<a href="%s">Read the freeze note</a>.</p>' % (preview_table(), DISCORD_HREF, NEW_ISSUE, FREEZE))

page('days/', 'A week with it: what you would do with an iPod now', 'Seven ordinary days with the player in your pocket, and exactly which buttons to press on each of them.', 'pink',
lead('A week with&nbsp;it.', 'Seven ordinary days. The phone stays in the&nbsp;bag.',
     y2('wheel/now-0.png', 480, 360, 'Now Playing: Sugar Plum Fairy from The Nutcracker')) +
day('monday', 'yellow', 'Monday, the&nbsp;7:42.', 'One hand on the rail, the other in your pocket. You want that record with the planets on it, and you know roughly where it is, because records have covers and you have a thumb. Three stops later you notice nobody has asked you to rate anything.',
    ['Music', 'Cover Flow', 'turn', 'Select/OK'], img('wheel/c-03.png', 480, 360, 'Cover Flow with The Planets in front'), 'bleed') +
day('tuesday', 'cyan', 'Tuesday, a song from a&nbsp;café.', 'It was playing when you paid, and you caught half a line. The café has Wi-Fi. You spell what you remember with the wheel, pick the one with the right cover, and carry on with your coffee while it arrives.',
    ['Extras', 'YouTube Music', 'Search'], img('ytm.png', 480, 360, 'The YouTube Music page in RepriseOS'), 'flip') +
day('wednesday', 'night', 'Wednesday, flour on both&nbsp;hands.', 'The player sits on the shelf and the speaker by the window does the singing. You chose it once, weeks ago. Everything you own, in any order, and not one message about a parcel in the middle of the&nbsp;onions.',
    ['Settings', 'Bluetooth', 'your speaker', 'Shuffle Songs'], img('radio.png', 480, 360, 'Bluetooth and Wi-Fi in the iPod’s Settings')) +
day('thursday', 'lime', 'Thursday, the back&nbsp;seat.', 'Somebody is seven, and it is an hour to grandma’s. You can hand this over without a second thought: there is no feed in it, no shop and nobody to talk to. Just a board of gems and a wheel to turn, and that turns out to be plenty.',
    ['Get More', 'Games', 'Bejeweled'], img('game-bejeweled.png', 480, 360, 'Bejeweled on the iPod: a full board, one red gem selected'), 'rise') +
day('friday', 'orange', 'Friday, eleven hours by&nbsp;train.', 'You packed on Thursday night: the cable, two audiobooks, a pile of podcasts. The computer said it was done, the player said it was fine to pull the plug. From here on you need a window seat and no signal at all.',
    ['Plug it in', 'drag it over', 'eject', 'go'], img('y2-connected.png', 480, 360, 'The player after a sync: OK to Disconnect'), 'flip') +
day('saturday', 'violet', 'Saturday, a box in the&nbsp;attic.', 'Inside is a laptop with a cracked hinge, and on it a library that stops in 2009. You plug the player in. The old program sees an iPod, because it has only ever known iPods, and gives it everything, down to the playlist you made for somebody whose name you now say differently.',
    ['Music', 'Playlists'], img('wheel/music-2.png', 480, 360, 'Playlists in the Music menu')) +
day('sunday', 'yellow', 'Sunday, the good&nbsp;headphones.', 'Nobody needs you before noon. Today the player you set up as a Rockbox gets its turn: folders the way you sorted them, files as large as they like, an equalizer with more bands than you have opinions.',
    ['Rockbox', 'Files', 'that folder', 'play'], img('rockbox-audio.png', 480, 360, 'Rockbox playing a song'), 'rise') +
scene('night', '<h2 class="off">One button opens the Quick&nbsp;Menu.</h2><div class="off big"><p>Hold <strong>Power</strong> for 0.5 s to open the Quick Menu over any screen on any firmware: iPod classic, RepriseOS, Rockbox, PodBox or RockPod (opt out in <strong>Quick Menu &gt; Advanced</strong> to restore <strong>Menu/Back + Select/OK</strong>). While Hold is on, holding Power opens the Quick Menu with an <strong>Unlock</strong> row at the top.</p><p>Bluetooth, Wi-Fi, FM Radio, Audio Output, USB and Restart iPod live inside. Press <strong>Menu/Back</strong> to close it without stopping your music.</p></div>') +
'''<section class="poster" data-poster="paper"><div class="read">
<h2>I want to</h2>
<div class="scroll"><table><thead><tr><th>You’d like to</th><th>So you</th></tr></thead><tbody>
<tr><th>hear everything, in any order</th><td>choose Shuffle Songs in the first menu.</td></tr>
<tr><th>find a record by its cover</th><td>open Music, then Cover Flow, and turn.</td></tr>
<tr><th>make it louder</th><td>turn the wheel while a song plays.</td></tr>
<tr><th>jump to the good part of a song</th><td>press Select/OK while it plays, then turn.</td></tr>
<tr><th>lose the cable</th><td>open Settings, then Bluetooth, and pick your headphones.</td></tr>
<tr><th>get online</th><td>open Settings, then Wi-Fi. Play changes the character set, Previous deletes, Next finishes.</td></tr>
<tr><th>have a song you don’t own yet</th><td>open Extras, then YouTube Music, and search.</td></tr>
<tr><th>have a new game</th><td>open Get More and choose one. It says how big it is and how long it will take.</td></tr>
<tr><th>put your own music on it</th><td>plug it into <a href="../sync/">your computer</a>, which will think it’s an iPod.</td></tr>
<tr><th>change Bluetooth, Wi-Fi, FM Radio or Audio Output, on any firmware</th><td>hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) to open the Quick Menu.</td></tr>
<tr><th>switch to another speaker, or restart a frozen iPod</th><td>open the Quick Menu, then choose Output or Restart iPod.</td></tr>
<tr><th>stop your pocket from skipping songs</th><td>press Power briefly. Hold turns on, so the wheel and buttons do nothing while music keeps playing. Press Power again to unlock.</td></tr>
<tr><th>listen to FM radio</th><td>plug in 3.5 mm headphones (the antenna), open the Quick Menu, and pick <strong>FM Radio &gt; On</strong> (native Radio screen) or <strong>Alt</strong> (Iridium Classic Radio player). Unplugging stops FM.</td></tr>
<tr><th>record your voice</th><td>not yet. <a href="../ipod-classic/#not-yet">Where Voice Memos stands</a>.</td></tr>
</tbody></table></div>
<p>We live days like these with our own player. Here and there something still goes wrong, and <a href="../progress/">What works so far</a> says where.</p>
<p>Want a cheat sheet for the buttons and menus? See <a href="../controls/">every button</a>, <a href="../finding-your-way/">finding your way around</a> and <a href="../everyday/">everyday tasks step by step</a>.</p>
</div></section>''' +
onward('pink', 'guide/', 'Before Monday, a quick start.', 'Getting started'))

page('iridium/', 'Iridium: the Linux distribution that runs vPod on the Y2', 'Iridium is the Linux distribution forked from Y2Linux that runs vPod, the iPod Classic emulator, and iPod firmware on the Innioasis Y2.', 'violet',
lead('The first thing you&nbsp;see.', 'Iridium is the Linux distribution forked from Y2Linux that runs on the Innioasis Y2. It is the stage manager: it wakes the player, runs the first-start questions, starts vPod, the iPod Classic emulator, keeps your music safe, and then has the good manners to disappear.',
     y2('iridium-dark-home.png', 480, 360, 'Iridium’s menu on the Y2')) +
scene('night', '<h2 class="left">One firmware, chosen&nbsp;once.</h2><div class="right big"><p>RepriseOS, Rockbox and iPod classic each have their own package. Pick the one you want in Innioasis Updater CE, or try its preview build, and that firmware boots straight into the player.</p><p>Iridium Full is the separate package for power users, tinkerers and developers. It adds the Linux desktop and the toolbox for people treating the Y2 as part iPod, part cyberdeck. It is not the pick for everyday listening.</p><p class="updater-actions"><a class="go" href="../get/#preview">Choose a firmware</a> <a class="go" href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview</a></p></div>') +
scene('orange', '<div class="left"><h2>The menu behind the&nbsp;menu.</h2><p class="big">Hold <strong>Power</strong> for 0.5 s on any screen (default on; opt out in <strong>Advanced</strong> to restore <strong>Menu/Back + Select/OK</strong>) to open the Quick Menu over your running firmware: headphones, Wi-Fi, FM Radio, USB, or another speaker.</p><p class="big">Press <strong>Menu/Back</strong> to close it without stopping your music.</p><p><strong>FM Radio</strong> offers <strong>Off</strong>, <strong>On</strong> (native iPod/RepriseOS Radio screen), <strong>Alt</strong> (Iridium Classic Radio player), and <strong>Online Station Info</strong>. Plug in 3.5 mm headphones as the antenna; unplugging stops FM.</p></div><div class="right">' + img('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu lying over a running iPod: FM Radio, USB, Wi-Fi, Bluetooth, Output, Wireless Audio, YouTube Music, Extras') + '</div>') +
scene('lime', '<div class="left5">' + img('iridium-light-general.png', 480, 360, 'Iridium’s General settings in the iPod’s light style') + '</div><div class="right7"><h2>It borrowed the iPod’s handwriting.</h2><p class="big">Same letters, same blue bar, same slide from one page to the next. The scroll bar only shows itself while your thumb is on the wheel, because that is when you need it. If you can’t tell where the iPod ends and Iridium begins, we did it right.</p></div>') +
scene('cyan', '<h2 class="left">It packs the&nbsp;bag.</h2><div class="right big"><p>When the player has started for the first time, you put the memory card in. Iridium asks your name, prepares the card for your iPod by itself, and asks about Wi-Fi: Select is <strong>Choose a Network</strong>, Menu is <strong>Don\'t connect</strong>. <strong>A new card is erased for this, so copy your files off it first.</strong> <a href="../guide/#card">What happens to the card</a>.</p><p>Iridium’s own screens are in English only for now. The iPod itself speaks many languages and asks for yours when it starts for the first time.</p><p>Your songs, playlists and settings live on that card. Move it to another Y2 and your iPod moves with it. To run those questions again later, open Settings, then Reset, then <strong>Set up again</strong>.</p><p>It also goes shopping. Get More is a shelf of games, little apps and additions for your iPod, with a proper page for each: what it is, who made it, how big it is.</p></div>' + strip([
  ('extras-item.png', 480, 360, 'An item’s page in Get More with its description, size and what it needs', 'Everything you want to know before you say yes.', ),
  ('extras-progress.png', 480, 360, 'A download with a progress bar in megabytes', 'It tells you how far along it is.'),
  ('extras-restart-confirm.png', 480, 360, 'A question: restart your iPod to finish?', 'And it asks before it interrupts the music.'),
  ('iridium-lock.png', 480, 360, 'Iridium Screen Lock tumbler matching the iPod classic', 'A four-number lock that follows your iPod.')])) +
onward('yellow', 'vpod/', 'How does an iPod run on a Y2?', 'See how vPod works.'))

page('vpod/', 'vPod: the iPod Classic emulator for the Innioasis Y2', 'vPod is an iPod Classic emulator on the Innioasis Y2. It runs iPod firmware on top of Iridium, the Linux distribution forked from Y2Linux.', 'yellow',
lead('The hardware layer.', 'vPod is an iPod Classic emulator. It recreates the iPod classic’s board in software so iPod firmware runs natively on the Y2.',
     duo_stage(y2('wheel/now-0.png', 480, 360, 'Now Playing on the iPod software running on vPod, the iPod Classic emulator'),
               duo('vpod-iphone-duo.png', 951, 669, 'The vPod iPhone app laid out for iPhone Duo: Now Playing on the left half of the inner display and the touch wheel on the right', up='../assets/'),
               'The same Now Playing screen on an iPhone Duo, in the iPhone and iPad app’s own layout: the iPod’s screen takes one half of the open inner display, and the touch wheel takes the other. The picture is the app’s layout preview; a capture from the iPhone Duo simulator will replace it.'),
     go=get_buttons()) +
scene('night', '<h2 class="left">They speak the same&nbsp;language.</h2><div class="right big"><p>Here is the lucky part. The chip inside the iPod classic and the chip inside the Y2 come from the same family. A sentence written for one makes sense to the other.</p><p>So nothing is translated. The iPod’s program runs on the Y2’s processor directly, at full speed, word for word as Apple wrote it.</p></div>') +
scene('yellow', '<div class="left"><h2>Then it reaches for something.</h2><p class="big">A program doesn’t only think. It touches things: the screen, the wheel, the disk. And the moment the iPod’s software reaches out, its hand closes on nothing, because none of those parts are here.</p><p class="big">That is where vPod stands.</p></div><dl class="talk off"><div><dt>“Draw this picture.”</dt><dd>vPod carries it to the Y2’s own screen, dot by dot.</dd></div><div><dt>“Read song number 212.”</dt><dd>It fetches the right piece of your memory card and calls it a hard disk.</dd></div><div><dt>“Send this to the headphone chip.”</dt><dd>It hands the sound to Linux, which knows where your headphones are.</dd></div><div><dt>“Somebody plugged in a cable.”</dt><dd>It lets the iPod do the talking. The computer hears an iPod because it is one.</dd></div></dl>') +
scene('pink', '<h2>Four storeys, one&nbsp;song.</h2><ul class="layers"><li data-poster="paper"><strong>The iPod</strong><span>Apple’s software, RepriseOS or Rockbox. It believes everything it is told.</span></li><li data-poster="yellow"><strong>vPod</strong><span>Plays every part of an iPod’s circuit board that isn’t the processor.</span></li><li data-poster="violet"><strong>Iridium and Linux</strong><span>Run the real screen, the real wheel, Wi-Fi, Bluetooth, the card and the battery.</span></li><li data-poster="night"><strong>The Y2</strong><span>Metal, glass and a wheel. The only thing here you can drop.</span></li></ul>') +
scene('cyan', '<div class="left"><h2>Fast enough for real-time&nbsp;audio.</h2><p class="big">Every hardware register read traps briefly into vPod. Early builds ran with Linux’s <code>user_debug=31</code> logging enabled, which wrote a full register dump on every trap and dragged playback down to one-seventh speed.</p><p class="big">Disabling that kernel logging dropped each trap from 155 microseconds to 4 microseconds and brought real-time audio back.</p></div>') +
scene('lime', '<h2 class="off">It never takes&nbsp;sides.</h2><div class="off big"><p>vPod copies the machine and never the person using it. It stands on the shared research of <a href="https://github.com/davidmonterocrespo24/qemu-ipod-classic">qemu-ipod-classic</a>, <a href="https://github.com/spirk0/retailos-y1">retailos-y1</a>, <a href="https://github.com/xXJSONDeruloXx/fliwheel">fliwheel</a>, and <a href="https://github.com/daniel5151/clicky">clicky</a>, and has no idea whether it is talking to Apple’s software, to RepriseOS or to Rockbox. It never edits any of them to make its own life easier. If one of them asks a question an iPod would answer, vPod answers it.</p><p>When it gets an answer wrong, that’s our bug, and we go and find it. <a href="../how-it-was-built/">Some of those hunts are good stories.</a></p></div>') +
scene('violet', '<h2 class="left">It runs on more than the&nbsp;Y2.</h2><div class="right big"><p>The same iPod, the same firmware, on the devices you already own. Each one has its own page, because each one holds the wheel differently.</p><ul class="hosts"><li><a href="y2/">On the Y2</a></li><li><a href="mac/">On a Mac</a></li><li><a href="android/">On Android</a></li><li><a href="windows/">On Windows</a></li><li><a href="linux/">On Linux</a></li><li><a href="ios/">On iPhone and iPad</a></li><li><a href="y2linux/">On Y2Linux</a></li><li><a href="web/">In a browser</a></li></ul></div>') +
onward('cyan', 'sync/', 'It even fools your computer.', 'Plug it in.'))

# --- vPod on each device it runs on ---
# One usage page per platform, written from the platform READMEs and the newest comms notes.
# Anything not yet shipped or not yet verified is labelled, never promised. Facts only.
page('vpod/y2/', 'Using vPod on the Innioasis Y2', 'How to use vPod, the iPod Classic emulator, on the Innioasis Y2: the real wheel and buttons, the Quick Menu, Get More, the memory card and the battery.', 'lime',
lead('The player it was made&nbsp;for.', 'On a Y2, vPod is not a window on a computer. It fills the screen, and the wheel under your thumb is the real one.', y2('wheel/main-0.png', 480, 360, 'The RepriseOS main menu on the Y2', '../../assets/'), go=get_buttons()) +
'''<article class="read">
<p class="small">This page is about using vPod on the Y2 day to day. For the first install, <a href="../../get/">How to get it</a> and the <a href="../../guide/">getting started guides</a> take it step by step.</p>
''' + emulator_note() + '''
<h2>Turn it on</h2>
<p>Hold <strong>Power</strong> for about 1.5 seconds to switch the Y2 on; a shorter press does nothing. If it ever stops answering, holding Power for about 10 seconds restarts it, and your music stays where it is.</p>
<h2>The wheel is the real one</h2>
<p>Nothing here is drawn on a touchscreen. The Y2’s own wheel does the scrolling, the four buttons around it press like they always did, and Select/OK sits in the middle. Turn the wheel to walk down a list, or, while a song plays, to make it louder. Press Select/OK to open the line you are on; hold it on a song for the song’s menu.</p>
<p>The Volume buttons on the side work on every screen, and pressed together they take a screenshot that waits in the Photos folder once you shut the iPod software down. Every press, long press and pair of buttons is on <a href="../../controls/">Every button</a>.</p>
<h2>The Quick Menu</h2>
<p>Hold <strong>Power</strong> for 0.5 s on any screen (or <strong>Menu/Back + Select/OK</strong>, if you opted out in <strong>Advanced</strong>) and the Quick Menu slides over whatever is running: Bluetooth, Wi-Fi, FM Radio, Audio Output, USB and Restart iPod. Press <strong>Menu/Back</strong> to close it without stopping your music. While Hold is on, holding Power opens it with an <strong>Unlock</strong> row at the top.</p>
<p>FM radio needs 3.5 mm headphones plugged in, because they are its antenna. Unplugging them stops the radio.</p>
<h2>Get More, on the player</h2>
<p>The shelf of games, small apps and additions lives on the Y2 itself. In RepriseOS it is in <strong>Extras</strong>; the iPod classic finds it in the Quick Menu; Iridium’s own menu carries it too. Every item has a page of its own: what it is, who made it, how big it is. The player shows how far along a download is, and it asks before it restarts the iPod to finish an install.</p>
<p><strong>Update Extensions</strong> brings every installed extension and add-on up to date in one go. It lives in Get More and in the Quick Menu.</p>
''' + strip([
  ('extras-item.png', 480, 360, 'An item’s page in Get More with its description, size and what it needs', 'Every item has a page before you say yes.'),
  ('extras-restart-confirm.png', 480, 360, 'A question: restart your iPod to finish?', 'And it asks before it interrupts the music.'),
], '../../assets/') + '''
<p class="capture-note">Pictures of the firmware screens the Y2 shows, smoothed the way the Y2 smooths them.</p>
<h2>The battery is the Y2’s own</h2>
<p>The iPod reads the battery inside the Y2: its percentage, the cable, whether it is charging. On the Y2 this is always on, and there is no switch for it. On the cable, the iPod shows its charging bolt; a full battery shows the plug. <a href="../../progress/">What works so far</a> says where the battery picture stands today.</p>
<h2>Everything lives on the card</h2>
<p>Your songs, your library and your settings all live on the microSD card. Move the card to another Y2 and your iPod moves with it. The player sets a new card up by itself, in the last step of the first start, and asks before it erases anything: <a href="../../guide/#card">what happens to the card</a>. The card has two parts, the ordinary storage a computer can open and the iPod’s own disk, and the player keeps them apart.</p>
<p>In <strong>Settings &gt; Reset</strong>, <strong>Set up again</strong> runs the first questions again and keeps your music; <strong>Erase microSD Card</strong> starts clean, and makes sure you meant it.</p>
<h2>What Iridium adds to a plain Y2Linux</h2>
<p>A Y2 can run Y2Linux on its own. Iridium is what turns it into an iPod: it starts the firmware you chose, asks your name and your iPod’s name on the first start, splits the card for the iPod, and runs the small services the iPod’s extensions talk to, such as Wi-Fi, Bluetooth, the radio and the audio output. It carries Get More and the updates, and Iridium Full adds a whole Linux desktop. You never need a terminal for any of it. <a href="../../iridium/">More about Iridium</a>.</p>
</article>''' +
scene('yellow', '<h2 class="left">The same iPod, wherever it&nbsp;runs.</h2><div class="right big"><p>The Y2 is where vPod feels most like an iPod, because everything about it is real: the wheel, the buttons, the battery, the cable. On other devices, vPod brings the same iPod to a window or a phone.</p><ul class="hosts"><li><a href="../mac/">On a Mac</a></li><li><a href="../android/">On Android</a></li><li><a href="../windows/">On Windows</a></li><li><a href="../linux/">On Linux</a></li><li><a href="../ios/">On iPhone and iPad</a></li><li><a href="../y2linux/">On Y2Linux</a></li><li><a href="../web/">In a browser</a></li></ul></div>') +
onward('yellow', '../mac/', 'The same iPod on your desk.', 'vPod on a Mac'))

page('vpod/mac/', 'Using vPod on a Mac', 'vPod, the iPod Classic emulator, on macOS: the wheel from a Force Touch trackpad, Mouse Lock for a mouse, your Mac battery in the iPod, Get More and Voice Memos.', 'yellow',
lead('An iPod on your&nbsp;desk.', 'vPod for macOS draws an iPod Classic on your screen and runs the firmware inside it. The wheel is your trackpad. The music is your Mac’s.', img('app-mac-window.png', 872, 1432, 'The vPod window on macOS: the black iPod Classic body, and the top bar with Hold, the firmware pill, Get More and the speaker', up='../../assets/', cls='frame photo app'), go=get_buttons()) +
'''<article class="read">
<p class="small">The Mac app is a preview, published with Iridium Full: <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">vPod 0.10.0 for macOS</a>. It is not notarized, so the first time you open it, right-click it and choose <strong>Open</strong>. Everything it needs is inside: no account, nothing to sign in to. This is iPod classic firmware throughout, running on an experimental iPod classic emulator that is improving regularly; bugs are expected, and <a href="https://discord.gg/zHrT2zrcek">the Discord</a> and <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">GitHub issues</a> are where they get fixed.</p>
<h2>The window</h2>
<p>vPod opens as a borderless iPod Classic: a metal body, the screen on top, the wheel below. A slim bar sits above it. On the left is the <strong>Hold</strong> switch; click it (or press <kbd>Option</kbd>+<kbd>H</kbd>) and the wheel and buttons go quiet while the music plays on. Beside it, the firmware pill names what is running: <strong>RepriseOS</strong> at first, and you can switch to iPod Classic OS 2.0.5, Rockbox, PodBox or RockPod. The <strong>+</strong> opens Get More. On the right sit the speaker with its volume, a battery pill, settings and close.</p>
<p>There are two ways for the emulator to run: <strong>Performance</strong>, the quick default, and <strong>Accurate</strong>, which sticks to the original hardware’s timings. You can change it any time, in the same menus as the firmware choice.</p>
<h2>The wheel from a Force Touch trackpad</h2>
<p>This is the trick to learn, because it turns the trackpad into the wheel. On a MacBook with a Force Touch trackpad, click anywhere inside the iPod’s body. The pointer disappears, the top bar reads <strong>Press any key to release</strong>, and the trackpad is the click wheel:</p>
<ul>
<li><strong>Move one finger in a circle</strong> to turn the wheel, like a thumb on the ring. A small circle steps one item at a time; a wide sweep runs down a list.</li>
<li><strong>Click</strong> to press the button your finger is over: the middle is Select/OK, the top Menu/Back, the bottom Play/Pause, the left Previous, the right Next.</li>
<li><strong>Hold the click down</strong> and the button stays pressed, the way a long press works on an iPod.</li>
<li><strong>Put two or more fingers down and click</strong>, and each finger holds the button under it. One finger in the middle and one above it is Menu/Back and Select/OK together.</li>
<li><strong>Press any key</strong> (Esc is a good one) and the trackpad goes back to being a trackpad. So does clicking another app.</li>
</ul>
<p>The trackpad ticks as you turn the wheel, and only when the iPod itself clicks: a list that has run out stays quiet. macOS keeps its own three- and four-finger swipes while you are captured, so hold those fingers still, or turn the gestures down in System Settings.</p>
''' + img('app-mac-trackpad-capture.png', 872, 1432, 'The vPod window while the trackpad is captured: the top bar reads Press any key to release, and a ring cue circles the wheel', up='../../assets/', cap='Captured: the bar asks for any key to release.', cls='frame photo app') + '''
<p>If you would rather clicks never captured the trackpad, untick <strong>Capture Trackpad on Click</strong> in the settings popover, the Device menu or the Quick Menu. The choice stays. <kbd>Cmd</kbd>+<kbd>T</kbd> takes the trackpad for the wheel whenever you want it, no click needed.</p>
<div class="aside"><p>This trick is new, and every trackpad is a little different. If yours does something odd, <a href="https://discord.gg/zHrT2zrcek">tell the Discord</a> what happened and which Mac it was.</p></div>
<h2>A MacBook Neo is a little different</h2>
<p>The MacBook Neo has only a multitouch trackpad, like the MacBooks before Force Touch. There, click-to-capture starts switched off, so an ordinary click stays an ordinary click. If you want the wheel trick anyway, switch <strong>Capture Trackpad on Click</strong> on in the settings popover, the Device menu or the Quick Menu.</p>
<h2>A regular mouse</h2>
<p>A mouse click never captures anything by default: the pointer stays a pointer. If you want the mouse to drive the wheel, switch on <strong>Mouse Lock on Click</strong> in the same three places. Then a click takes the mouse for the wheel: moving it moves a finger around the ring, clicking presses the button under that finger, and any key or a right-click hands the mouse back. A Magic Mouse counts as a mouse here, so give it Mouse Lock too.</p>
<h2>Touch, when your Mac has it</h2>
<p>On a MacBook Pro with a touch screen, or with an iPad beside the Mac over Sidecar, you can touch the drawn wheel itself: drag in a circle to turn it, tap to press, and rest a finger for half a second to hold the button down. Two fingers hold two buttons. This is built and lab-tested; a real touch screen or Sidecar screen is still to be tried, so if yours does it, tell us how it feels.</p>
<h2>Your music, your Mac’s way</h2>
<p>The iPod’s disk is a folder on your Mac. Press <kbd>Cmd</kbd>+<kbd>M</kbd> and it appears in the Finder like a drive; unmount it and vPod takes it back. The app fills the iPod’s library from the <strong>Music</strong>, <strong>Videos</strong> and <strong>Photos</strong> folders you already have, and anything you drop into the drive’s <strong>Import</strong> folder joins the library at the next start. Songs you bought or ripped come over; streaming-only rentals never did work on an iPod, and they do not start here either.</p>
<p><strong>Device &gt; Drive &amp; Folder Sync &gt; Change Location…</strong> moves vPod’s files wherever you like, a removable drive included. vPod keeps everything of its own inside a <code>.vpod-store</code> folder there and leaves the rest of that folder exactly as it was; a <code>.vpod-store</code> that already belongs to another vPod is refused, not mixed.</p>
<h2>Get More on the +</h2>
<p>The <strong>+</strong> in the top bar, between the firmware pill and the speaker, opens the same shelf as <strong>Device &gt; Get More</strong> (<kbd>Cmd</kbd>+<kbd>G</kbd>): extensions, games and apps from the RepriseOS catalog, each with its page and its size, installed and removed for you. It shows when the running firmware has a shelf, which in this build means RepriseOS, and it waits while the Finder drive is mounted. Taking something off keeps it off; an extension you installed yourself stays.</p>
''' + strip([
  ('extras-item.png', 480, 360, 'An item’s page in Get More: what it is, who made it, how big it is', 'The shelf, with a page for every item.'),
  ('game-bejeweled.png', 480, 360, 'Bejeweled on the iPod: a full board, one red gem selected', 'A click-wheel game, played with the trackpad as the wheel.'),
], '../../assets/') + '''
<p class="capture-note">The window pictures are the Mac app itself; the shelf pictures are the guest’s own screens, smoothed the way the Y2 smooths them.</p>
<h2>The battery in the guest is yours</h2>
<p>The iPod reads your Mac’s battery: the percentage, the cable, charging. On the cable the iPod shows the bolt; full shows the plug; on battery it shows the real number. A Mac without a battery shows 100 % on battery. This is on by default, and <strong>Device &gt; Battery Status Passthrough</strong> (also in the Quick Menu) turns it off, which pins the guest at 100 % on battery. Plug in or unplug, and the iPod notices within about a second.</p>
''' + img('app-mac-battery-charging.png', 872, 1432, 'The vPod window while the Mac charges: the guest status bar shows the charging bolt', up='../../assets/', cap='The Mac on the cable, and the guest shows the bolt.', cls='frame photo app') + '''
<h2>Voice Memos, from the Mac’s microphone</h2>
<p>The Audio popover carries a switch, <strong>Share Mac microphone (Voice Memos)</strong>, and it is on by default. With it, the guest’s Voice Memos hears the Mac’s microphone. Recording a memo end to end is still being finished; the switch and the sound path are in.</p>
<h2>Films</h2>
<p>The Mac build carries the pieces that decode a film and keep its picture with its sound. Watching one start to finish inside the app is not proven yet. <a href="../../progress/">What works so far</a> keeps the score.</p>
<h2>The keyboard, for a quick hand</h2>
<div class="scroll"><table><thead><tr><th>Keys</th><th>What they do</th></tr></thead><tbody>
<tr><th><kbd>W</kbd>/<kbd>S</kbd> or <kbd>Up</kbd>/<kbd>Down</kbd></th><td>Turn the wheel.</td></tr>
<tr><th><kbd>A</kbd>/<kbd>D</kbd> or <kbd>Left</kbd>/<kbd>Right</kbd></th><td>Previous and Next.</td></tr>
<tr><th><kbd>Enter</kbd> or <kbd>Return</kbd></th><td>Select.</td></tr>
<tr><th><kbd>Space</kbd></th><td>Play/Pause.</td></tr>
<tr><th><kbd>Backspace</kbd> or <kbd>Escape</kbd></th><td>Menu/Back.</td></tr>
<tr><th><kbd>Option</kbd>+<kbd>H</kbd></th><td>The Hold switch.</td></tr>
<tr><th><kbd>Cmd</kbd>+<kbd>R</kbd></th><td>Restart the iPod.</td></tr>
<tr><th><kbd>Cmd</kbd>+<kbd>M</kbd></th><td>Mount or unmount the drive in the Finder.</td></tr>
<tr><th><kbd>Cmd</kbd>+<kbd>G</kbd></th><td>Get More.</td></tr>
<tr><th><kbd>Cmd</kbd>+<kbd>T</kbd></th><td>Take the trackpad for the wheel.</td></tr>
<tr><th><kbd>Cmd</kbd>+<kbd>Q</kbd></th><td>Quit vPod.</td></tr>
</tbody></table></div>
</article>''' +
onward('cyan', '../android/', 'The same iPod, in your pocket.', 'vPod on Android'))

page('vpod/android/', 'Using vPod on Android', 'vPod, the iPod Classic emulator, on Android: the touch wheel, hardware keys and Back, battery passthrough, Get More and the click you can feel.', 'orange',
lead('An iPod in your&nbsp;pocket.', 'The phone you already carry runs the iPod Classic firmware, wheel and all. The wheel is your finger now.', img('app-android-main.png', 1080, 2340, 'The vPod app on Android: the light iPod Classic body, the RepriseOS main menu on the screen, and the touch wheel below', up='../../assets/', cls='frame photo app'), go=get_buttons()) +
'''<article class="read">
<p class="small">The Android app is a preview, published with Iridium Full: <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">vPod 0.10.0 for Android</a>, an APK you install yourself. Let the phone install apps from outside its store, open the file, and it appears with everything inside. It runs on 64-bit and 32-bit phones. This is iPod classic firmware throughout, running on an experimental iPod classic emulator that is improving regularly; bugs are expected, and <a href="https://discord.gg/zHrT2zrcek">the Discord</a> and <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">GitHub issues</a> are where they get fixed.</p>
<h2>The first start</h2>
<p>On Android 11 and later the app asks once for access to all files, so its iPod drive can live in a folder you can see. Say yes and the drive is <code>/storage/emulated/0/vPod</code>; say no and it lives inside the app’s own space instead. Nothing is erased either way.</p>
<h2>The shape it takes</h2>
<p>On a normal phone, vPod draws the iPod Classic body: screen on top, wheel below, the way it sits in your memory. On a small or square screen (the Unihertz Titan 2, the Titan Pocket, a BlackBerry Passport, a closed Galaxy Z Flip, and their kind) the iPod’s picture fills the screen and a small round button floats at the edge: tap it for the controls, hold it for Menu/Back, and draw circles anywhere on the screen to scroll. On a phone whose screen is exactly 240 pixels tall, the iPod’s picture sits on it one to one, unscaled.</p>
''' + img('app-android-titan2.png', 1076, 1200, 'The app on a Unihertz Titan 2: the iPod fills the screen, with the round controls button at the top right', up='../../assets/', cap='On a square screen, the iPod fills it and the controls float at the edge.', cls='frame photo app') + '''
<h2>The touch wheel</h2>
<p>Drag a finger in a circle on the wheel to scroll, and the wheel follows your finger: stop, and it stops. Tap a spot to press the button under it, or the middle for Select/OK. Rest a finger for half a second to hold that button down. A tap anywhere else counts as the middle button. While you drag, a faint ring traces your finger, so you can see the circle you are making; it fades when you let go.</p>
<p>On the Titan 2 and Titan 2 Elite, the little pad beside the keyboard drives the wheel as well: a circle of the thumb on the lower half of the screen turns the iPod’s wheel without ever tapping a key.</p>
<h2>Hardware keys, and Back</h2>
<p>The phone’s own <strong>Back</strong> button or swipe is Menu/Back. The volume keys set the iPod’s volume. The lock screen, the notification, Bluetooth headphones and a car’s steering wheel can pause, skip and go back a track, and those presses reach the iPod. A hardware keyboard works the usual way: <kbd>W</kbd>, <kbd>A</kbd>, <kbd>S</kbd>, <kbd>D</kbd> and the arrows, <kbd>Enter</kbd> for Select/OK, <kbd>Space</kbd> for Play/Pause, <kbd>Backspace</kbd> or <kbd>Escape</kbd> for Menu/Back, and any key the iPod has no use for counts as Select/OK.</p>
<h2>The battery is the phone’s own</h2>
<p>The iPod reads the phone’s battery: the real percentage, the cable, charging. In the <strong>Controls</strong> menu, <strong>Battery passthrough</strong> is on by default; switching it off pins the guest at 100 % on battery. A device without a battery shows the same 100 %.</p>
<h2>Get More</h2>
<p><strong>Get More Extensions</strong> brings extensions from the RepriseOS catalog onto the iPod. The iPod owns its drive while it runs, so a finished install waits in a hidden folder and joins at the next start. <strong>Import Music Folder</strong> brings a folder of songs in the same way. There is no game downloader in the app yet.</p>
<h2>You can feel the clicks</h2>
<p>The iPod’s own clicks drive the vibration, not a timer. A tick for a wheel click; quiet when the iPod goes quiet, at the end of a list, the edge of a game board or the last letter of a word.</p>
<h2>The drive</h2>
<p>Songs in the phone’s <strong>Music</strong>, <strong>Audiobooks</strong> and <strong>Movies</strong> folders are indexed into the iPod’s library, covers and all. The iPod’s own disk stays in the folder from the first start, and vPod keeps its installing and its library work out of your way otherwise.</p>
<h2>Two engines</h2>
<p>As on the desktop, <strong>Performance</strong> is the quick default and <strong>Accurate</strong> sticks to the original timings. Choosing another firmware or the other engine restarts vPod.</p>
<h2>Known gaps, said plainly</h2>
<div class="aside"><p>Songs in AAC (the format iTunes and iPhones use) do not play in this build yet. A setting changed a moment before vPod stops can be lost. And on a Titan 2 Elite the app can crash while starting. All three are known and being worked on; <a href="https://discord.gg/zHrT2zrcek">the Discord</a> knows where each stands.</p></div>
</article>''' +
onward('cyan', '../windows/', 'The same iPod on a big screen.', 'vPod on Windows'))

page('vpod/windows/', 'Using vPod on Windows', 'vPod, the iPod Classic emulator, on Windows: the Quick Menu, Trackpad Wheel Mode, Mouse Lock, touch screens and your PC battery in the guest.', 'cyan',
lead('An iPod on the&nbsp;PC.', 'The Windows build runs the same iPod Classic in its own window, with the wheel mapped to your trackpad, a touch screen or the mouse.', img('wheel/main-0.png', 480, 360, 'The RepriseOS main menu as the guest draws it', up='../../assets/'), go=get_buttons()) +
'''<article class="read">
<p class="small"><strong>Close to ready.</strong> A Windows test build is on the <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">0.9.0 preview release</a> (<code>vPod-windows-x64-0.10.0-test.1.zip</code>), and it has not been run on a Windows PC yet, so treat this page as the plan it is built to. The test build is the host only: it opens the window, but it does not carry a runner yet, so the iPod cannot start until one is supplied with <code>VPOD_RUNNER</code>. <a href="../../developers/">For developers</a> says where the source lives.</p>
<h2>The window</h2>
<p>A borderless iPod Classic with a bar on top: the <strong>Hold</strong> switch, the firmware pill (<strong>RepriseOS</strong> first, then iPod Classic OS 2.0.5, Rockbox, PodBox or RockPod), a <strong>+</strong> for Get More, the speaker with a volume slider of its own, a battery pill, settings and close. <strong>Performance</strong> and <strong>Accurate</strong> modes sit in the same menus. A right-click anywhere (or <kbd>F10</kbd>) opens the Quick Menu: switch the firmware, choose the mode, toggle Hold, sync your music folder, Get More, battery passthrough, and the acrylic look of the window itself.</p>
<h2>The wheel</h2>
<p>On a laptop with a precision touchpad, a click inside the iPod takes the touchpad for the wheel, the same trick as on the Mac: move a finger in a circle to scroll, click to press the button under it, and any key or a right-click gives the touchpad back. On Windows 10 the app cannot tell a touchpad from a mouse by the click, so use <strong>Mouse Lock</strong> instead: switch it on, click the wheel, and the mouse becomes the finger. On a touch screen, tap to press and drag in a circle to scroll. A plain mouse never gets captured unless you ask for Mouse Lock, and moving one hands a captured touchpad straight back.</p>
<h2>Battery and music</h2>
<p>The iPod reads the PC’s battery through the Quick Menu’s <strong>Battery Status Passthrough</strong>, on by default: the real percentage, the bolt on charge, 100 % Charged when full, and 100 % on battery with no mark on a desktop PC without a battery. Music goes into a folder drive (your <strong>Music</strong> folder by default) and the Quick Menu syncs it into the iPod’s library.</p>
<h2>Keyboard</h2>
<p><kbd>W</kbd>, <kbd>A</kbd>, <kbd>S</kbd>, <kbd>D</kbd> and the arrows turn the wheel and skip, <kbd>Enter</kbd> is Select/OK, <kbd>Space</kbd> is Play/Pause, <kbd>Backspace</kbd> or <kbd>Escape</kbd> is Menu/Back, <kbd>H</kbd> is Hold and <kbd>F10</kbd> opens the Quick Menu.</p>
</article>''' +
onward('pink', '../linux/', 'And on Linux, the same again.', 'vPod on Linux'))

page('vpod/linux/', 'Using vPod on Linux and Alpine', 'vPod, the iPod Classic emulator, on Linux desktops and on Alpine armv7: the folder drive, importing music, the Quick Menu and battery passthrough.', 'violet',
lead('The same iPod, on your own&nbsp;terms.', 'On a Linux desktop the iPod runs in a window that follows your theme. On Alpine, it is a package for small ARM boards.', img('wheel/main-0.png', 480, 360, 'The RepriseOS main menu as the guest draws it', up='../../assets/'), go=get_buttons()) +
'''<article class="read">
<p class="small">A Linux x86-64 test build is on the <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">0.9.0 preview release</a> (<code>vPod-linux-x64-0.10.0-test.1.tar.gz</code>): unpack it and run <code>./vpod-host</code>. It needs glibc 2.36 or later, SDL2 and FAAD2. Its self-test passes; it has not been run on a native Linux desktop yet. The Alpine package still comes from the source, and <a href="../../developers/">For developers</a> says where the source lives and how it is built.</p>
<h2>On a Linux desktop</h2>
<p>Build it with <code>make -C platform/linux</code> and run <code>vpod-host</code>. With SDL2 installed you get the windowed iPod; without it, the same host runs headless. The window follows your desktop’s light or dark theme (GTK and Plasma are read), and the toolbar carries the Hold switch, the firmware pill, the <strong>+</strong> for Get More, the speaker with its own volume slider, a battery pill and settings.</p>
<p>The iPod’s disk is a folder: <code>~/.local/share/vpod/drive</code> by default, or any folder you point it at. <code>vpod-host --sync</code> copies MP3, M4A, M4B, WAV and AIFF files in and writes the iPod’s library; <code>--import</code> adds more later. The guest writes its changes straight back into that folder.</p>
<p>A right-click (or <kbd>F10</kbd>) opens the Quick Menu: switch the firmware or the mode, Hold, Trackpad Wheel Mode, Mouse Lock, the theme, battery and quit. On a laptop, a touchpad click or contact inside the window takes the touchpad for the wheel, the Mac way; any key gives it back, and a mouse is never captured unless you switch <strong>Mouse Lock</strong> on. On a touch screen, tap to press and drag circles to scroll.</p>
<p>The iPod reads the laptop’s battery every second: the percentage, the cable, charging, full. <strong>BATTERY: ON/OFF</strong> in the Quick Menu turns that off, and it stays off. A desktop without a battery shows 100 % on battery.</p>
<p>Films need a separate helper program, <code>podium-video</code>, which this target does not build yet; without it the film screens open but show no picture.</p>
<h2>On Alpine, on small ARM boards</h2>
<p>The Alpine armv7 package carries the same host and the same runner for 32-bit ARM boards. It installs <code>vpod-classic</code> with a desktop entry, keeps its files under your data folder, and picks its drive the same way: a folder by default, or an existing disk image. Where the board allows executable guest memory, the fast path runs; where it does not, the interpreter takes over and the behaviour stays the same.</p>
</article>''' +
onward('lime', '../ios/', 'And in a pocket again.', 'vPod on iPhone and iPad'))

page('vpod/ios/', 'Using vPod on iPhone and iPad', 'Where vPod, the iPod Classic emulator, stands on iPhone and iPad: a touch wheel that works like the Mac trackpad, and no installable build yet.', 'lime',
lead('Not in your pocket&nbsp;yet.', 'The iPhone and iPad build exists and boots the iPod in the lab, but there is nothing to install on a device yet. Here is what it will be.',
     duo('vpod-iphone-duo.png', 951, 669, 'The vPod iPhone app laid out for iPhone Duo: Now Playing on the left half of the inner display and the touch wheel on the right', cap='The iPhone and iPad app laid out for iPhone Duo: the same Now Playing screen as the Y2, with the touch wheel beside it. The picture is the app’s layout preview; a capture from the iPhone Duo simulator will replace it.'),
     go=get_buttons()) +
'''<article class="read">
<p class="small">There is no signed iPhone or iPad build today. The app builds for the simulator from the source, and that is the honest state of it. When there is something to install, this page will say how to use it.</p>
<h2>What it will be</h2>
<ul>
<li><strong>The touch wheel carries over from the Mac.</strong> A finger down puts the wheel where your finger is; a circle turns it step by step; a tap presses; resting a finger for half a second holds the button; a second finger holds a second button. The whole screen can act as the wheel if you want it.</li>
<li><strong>The screen and the wheel share the space well.</strong> On an iPhone the wheel sits under the screen; on an iPad they sit side by side in landscape and stack in portrait; Split View and Stage Manager windows work. On a folding iPhone the screen takes one half of the hinge and the wheel the other, and nothing crosses the hinge.</li>
<li><strong>Haptics you can feel.</strong> Each step and click of the wheel ticks the Taptic Engine, driven by the iPod’s own clicks.</li>
<li><strong>Your battery, honestly.</strong> The iPod reads the iPhone’s real battery, with the switch to turn that off.</li>
</ul>
</article>''' +
onward('violet', '../y2linux/', 'And back where it started.', 'vPod on Y2Linux'))

page('vpod/web/', 'vPod on the web: the iPod Classic emulator in a browser tab', 'vPod, the iPod Classic emulator, in a browser tab: the same iPod firmware and the same wheel, with no install. How the browser build will work and where it stands.', 'cyan',
lead('An iPod in a browser&nbsp;tab.', 'The same iPod Classic emulator, running in the browser as WebAssembly. Nothing to install: the page opens, and the wheel is there.', img('wheel/main-0.png', 480, 360, 'The RepriseOS main menu as the guest draws it', up='../../assets/'), go=get_buttons()) +
'''<article class="read">
<p class="small"><strong>Being built.</strong> The browser build is in development, and there is no public page for it yet. This page says how it will work. When it opens, <strong>Use On Web</strong> on the <a href="../">vPod page</a> will bring you here.</p>
<h2>What it is</h2>
<p>vPod runs in the browser as WebAssembly: the same iPod Classic emulator that runs on the Y2, a Mac or a phone. There is nothing to install. The emulator and the firmware load in the tab, and the click wheel is on the page.</p>
<h2>Your drive</h2>
<p>Your songs and your iPod’s library live in a folder on your computer. The browser’s File System Access API lets you hand vPod a local folder as its drive, and vPod streams the pieces it needs as it runs.</p>
<h2>vPod and vPod Play</h2>
<p>A switcher chooses what loads. <strong>vPod</strong>, the whole iPod Classic emulator, is the default landing; <strong>vPod Play</strong> loads the click-wheel games on their own. The app also carries donation buttons if you want to support the project.</p>
</article>''' +
onward('night', '../', 'That is every place it runs.', 'Back to vPod'))

page('vpod/y2linux/', 'Using vPod on Y2Linux and Y2Reborn', 'vPod, the iPod Classic emulator, as an app for Y2Linux and Y2Reborn instead of inside Iridium: the drive on the microSD, USB passthrough and the Quick Menu.', 'violet',
lead('An app, not the whole&nbsp;player.', 'On Y2Linux and Y2Reborn, vPod runs as one app among others: your drive on the memory card, your computer still seeing an iPod, and the rest of the system left alone.', img('wheel/main-0.png', 480, 360, 'The RepriseOS main menu as the guest draws it', up='../../assets/'), go=get_buttons()) +
'''<article class="read">
<p class="small">This target is being built: its pieces are written and their self-tests pass, but it has not run inside a published Y2Linux or Y2Reborn system yet, so there is nothing to install today. This page says how it is meant to work.</p>
<h2>How it is meant to work</h2>
<ul>
<li><strong>The drive lives on your memory card.</strong> vPod keeps its iPod disk inside a <code>.vpod-store</code> folder at the root of the microSD card, next to your other files, and refuses a folder that already belongs to another vPod. Nothing on the card is erased. You can point it at a folder instead, or at a disk image.</li>
<li><strong>Your computer still sees an iPod.</strong> USB passthrough stays with the player: the iPod’s own USB answers the cable, as it does on the Y2 today.</li>
<li><strong>Drag songs onto the card and they arrive.</strong> Files you drop in are indexed into the iPod’s library at the next start.</li>
<li><strong>The Quick Menu opens with Menu/Back + Play/Pause.</strong> Held together, it opens over the iPod at once.</li>
<li><strong>And the Reborn player can share the same library.</strong> In Iridium, a menu row can switch the player to the Reborn interface, and the music library stays shared between the two.</li>
</ul>
</article>''' +
onward('night', '../', 'That is every place it runs.', 'Back to vPod'))

page('repriseos/', 'RepriseOS on the Y2 with vPod, the iPod Classic emulator', 'RepriseOS on the Innioasis Y2: vPod, the iPod Classic emulator, runs it on Iridium, the Linux distribution forked from Y2Linux, with Wi-Fi and YouTube Music.', 'pink',
lead('The iPod, continued.', 'Apple put down the pen in 2014. A handful of people picked it up again and called the next chapter RepriseOS.', y2('wheel/c-05.png', 480, 360, 'Cover Flow in RepriseOS')) +
scene('paper', '<h2 class="left">Everything you remember, plus the things you asked&nbsp;for.</h2><div class="right big"><p>It is still the iPod. Cover Flow still flips, the clock still ticks. RepriseOS adds an equalizer, a playback queue, new looks, and folder import.</p><p>All of that is the work of the <a href="https://repriseos.com">RepriseOS</a> team. We only gave it a new place to live.</p><p><strong>FM radio</strong> now works in <strong>Alt</strong> mode and native <strong>On</strong> mode with 3.5 mm headphones plugged in (physical unplug and listening checks still open). <strong>Voice Memos</strong> recording is <a href="../ipod-classic/#not-yet">not working yet</a>.</p></div>') +
scene('night', '<h2 class="left5">Then we taught it to go&nbsp;online.</h2><p class="big right7">The Y2 has Wi-Fi, Bluetooth and an FM tuner. Our extensions match the iPod’s own menus. Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) to open the Quick Menu on any firmware.</p>' + strip([
  ('wheel/more-0.png', 480, 360, 'Get More in RepriseOS', '<strong>Get More.</strong> A shelf of games, apps and additions, right inside the iPod.'),
  ('ytm.png', 480, 360, 'YouTube Music in RepriseOS', '<strong>YouTube Music.</strong> Find a song with the wheel and keep it for the train.'),
  ('radio.png', 480, 360, 'Settings in RepriseOS on the player, with Bluetooth and Wi-Fi in the list', '<strong>Wi-Fi and Bluetooth.</strong> In Settings, between Appearance and Audiobooks, where you’d look for them.')])) +
scene('paper', '<div class="left5">' + img('video-reprise-play.png', 480, 360, 'The Earth at night, in a test film on the player', cap='A test film on the Y2. It runs, but not smoothly yet.') + '</div><div class="right7"><h2>Films need a little&nbsp;longer.</h2><p class="big">RepriseOS opens a film, but the picture stutters, and jumping to another place goes wrong. For films today, <a href="../rockbox/#films">Rockbox</a> is the one.</p><p><a href="../progress/#limits">Known problems today</a> says when that changes.</p></div>') +
scene('yellow', '<h2 class="left">Yes, the games.</h2><p class="big right">Somewhere in a drawer you still have a high score. The old click-wheel games run again, and next to them the new ones fans have written since: a 2048, and arcade favourites like PAC-MAN. Here is what they look like on the wheel.</p>' + strip([
  ('game-bejeweled.png', 480, 360, 'Bejeweled on the iPod: a full board, one red gem selected', 'Bejeweled.'),
  ('game-pacman.png', 480, 360, 'PAC-MAN played with the click wheel: 70 points on stage 1', 'PAC-MAN.'),
  ('game-tetris.png', 480, 360, 'Tetris on the iPod: a red piece falling over level 1', 'Tetris.'),
  ('game-spore.png', 480, 360, 'Spore Origins, level 1, played with the click wheel', 'Spore Origins.'),
  ('game-sims-bowling.png', 480, 360, 'The Sims Bowling: the power bar set for the first frame', 'The Sims Bowling.'),
  ('game-vortex.png', 480, 360, 'Vortex, built into the iPod software, level 1', 'Vortex.'),
  ('game-2048.png', 480, 360, '2048, a community game written for the iPod, with two tiles on the board', '2048, written by the community.'),
  ('game-list.png', 480, 360, 'The iPod Games menu: Bejeweled, Bounce, Doom and iPod Quiz', 'The Games menu.')])) +
scene('paper', '<div class="mid small"><p><strong>About the games.</strong> Every game name, picture and character on this page belongs to its owner. We show them for archival, fair-use purposes, to keep a record of software that would otherwise be lost. Click-wheel games come from public archival sources, and you must own a copy lawfully to play them. The Iridium and vPod developers take no responsibility for use that goes against the terms on which a game was sold.</p></div>') +
scene('pink', '<h2 class="off">We don’t touch a&nbsp;thing.</h2><p class="big off">RepriseOS on the Y2 is RepriseOS, straight from its makers. Our additions are ordinary extensions, the kind anybody can write. <a href="extensions/">Browse every extension, ours included</a>. When they release a new version, you get the new version.</p><p class="big off"><a href="../developers/">How to write one yourself</a></p>') +
updater_lander('RepriseOS', 'yellow', 'https://github.com/y1-community/repriseos-vpod', '0.5.5') +
onward('lime', 'ipod-classic/', 'Prefer it the way it was?', 'Exactly as you left it.'))

page('ipod-classic/', 'iPod classic on the Y2: Apple’s firmware through vPod', 'Apple’s iPod classic software, menus unchanged, runs on the Y2 through vPod, the iPod Classic emulator, on Iridium, the Linux distribution forked from Y2Linux.', 'lime',
lead('Exactly as you left&nbsp;it.', 'Version 2.0.5. The last one Apple made. The menus are exactly as Apple left them. It runs on the Innioasis Y2 through vPod, the iPod Classic emulator, on top of Iridium.', y2('wheel/music-0.png', 480, 360, 'The Music menu of the iPod classic software, running in vPod')) +
scene('paper', '<div class="mid big"><p>You know this one. You know that a slow thumb goes one song at a time and a fast thumb goes through the alphabet. You know the screen where you typed your name with a wheel. You know that holding Select/OK does something, though you’re not sure what.</p><p>There was a 160-gigabyte brick in your coat for years, and it never once asked you to update an app.</p></div>') +
scene('violet', '<div class="left"><h2>Nothing new.<br>That’s the feature.</h2><p class="big">No additions, no accounts, no network. Playlists, Genius, Notes, a stopwatch, and a combination lock for your diary. If you want to know what the rest of this project is measured against, it is this.</p></div><div class="right">' + img('classic-lock.png', 480, 360, 'The combination lock screen of the iPod') + '</div>') +
scene('cyan" id="not-yet', '<h2 class="left">Where FM radio and voice recording&nbsp;stand.</h2><div class="right big"><p><strong>FM radio (working in part).</strong> Open the Quick Menu and pick <strong>FM Radio</strong>. <strong>On</strong> mode shows the native iPod/RepriseOS Radio row and screen when 3.5 mm headphones are plugged in as the antenna; <strong>Alt</strong> mode launches Iridium’s Classic Radio player; <strong>Online Station Info</strong> looks up station names by IP or city search. Unplugging stops the tuner and FM audio (simulated unplug verified live; physical unplug and listening checks are still open).</p><p><strong>Voice recording (not yet).</strong> Voice Memos is in the menu, but the Y2 Linux kernel does not expose a microphone capture device yet, and the iPod’s headset chip path is unfinished.</p></div>') +
scene('night', '<h2 class="left">And when you miss the&nbsp;future?</h2><p class="big right">Hold <strong>Power</strong> for 0.5 s on any screen (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>). The Quick Menu opens over Apple’s software with Wi-Fi, Bluetooth, FM Radio and Audio Output on every firmware.</p>') +
updater_lander('iPod classic', 'violet', 'https://github.com/y1-community/ipod-classic-vpod', '2.0.5') +
onward('orange', 'rockbox/', 'There’s always one who won’t do as told.', 'The rebel.'))

page('rockbox/', 'Rockbox on the Y2 with vPod, the iPod Classic emulator', 'Rockbox, the open iPod firmware, runs on the Innioasis Y2 through vPod, the iPod Classic emulator, on Iridium, the Linux distribution forked from Y2Linux.', 'orange',
lead('The rebel.', 'Rockbox has been throwing out the software on music players since 2001. It wasn’t going to skip this one. This is the most feature-complete and stable Rockbox port for the Y2, because it runs the stable iPod Classic Rockbox firmware itself.', y2('rockbox-audio.png', 480, 360, 'A song playing in Rockbox')) +
scene('night', '<h2 class="left">It plays what you&nbsp;have.</h2><div class="right big"><p>FLAC, Ogg, that one strange file from 2004. No library to build, no computer to ask. Drop a folder on the card and press play.</p><p>Then change the way it looks, the way it sounds, the way it scrolls. Rockbox has a setting for everything, and a setting for how you’d like to see the settings.</p></div>') +
scene('orange', '<div class="left5">' + img('guide/rb-look-usual.png', 480, 360, 'The Bluetooth page in Rockbox’s usual black and gold') + img('guide/rb-look-theme.png', 480, 360, 'The same page in the theme Themify 2: turquoise on dark blue') + '</div><div class="right7"><h2>It keeps its own&nbsp;style.</h2><p class="big">Wi-Fi, Bluetooth, FM Radio and YouTube Music wear whatever theme you pick. <a href="../everyday/#theme">How to give it a new look.</a></p><p class="big"><strong>Bluetooth and Wi-Fi add-ons are previews.</strong> Not every build carries every part yet.</p><p class="big"><strong>The Quick Menu always works.</strong> Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) on any firmware for Bluetooth, Wi-Fi, FM Radio and Audio Output.</p></div>') +
scene('paper', '<div class="left5">' + img('video-rockbox-menu.png', 480, 360, 'Rockbox’s film player, Play from beginning chosen', cap='Open the film in Files, then choose Play from beginning.') + '</div><div class="right7"><h2 id="films">It plays films&nbsp;too.</h2><p class="big">Smoothly, with picture and sound. We watch them on our own Y2, in Rockbox and in its fork RockPod.</p><p>They have to be MPEG films, files that end in <code>.mpg</code>. The screen is 320 by 240 for Rockbox, so that is the best size. Jumping to another place in a film isn’t confirmed on a player yet. <a href="../progress/">What works so far</a> says when it is.</p></div>') +
scene('yellow', '<h2 class="off">A few things to&nbsp;know.</h2><div class="off big"><p>Rockbox requires a Windows-format (FAT32) card, which works with Macs too. Card setup always creates FAT32.</p><p>It shares the same card and Music folder with iPod firmwares.</p><p><strong>FM Radio</strong> works through <code>fm_radio.rock</code> (Rockbox 4.0) or Quick Menu <strong>FM Radio &gt; Alt</strong> with 3.5 mm headphones plugged in. Voice recording does <a href="../ipod-classic/#not-yet">not work yet</a>.</p><p><strong>The side Volume buttons do nothing in Rockbox 4.0.</strong> They map to the iPod’s headphone-remote volume buttons. Most Rockbox builds omit the <a href="https://terminalbytes.com/reverse-engineering-ipod-classic-mikey-chip/">Mikey chip</a> driver they need, and the Y2’s 3.5 mm jack does not support inline remote button controls. Set the volume with the wheel on Now Playing.</p><p><a href="../progress/">What works so far</a> tracks what is verified on a real Y2. Next: <a href="../guide/rockbox/">Getting started with Rockbox</a>.</p></div>') +
updater_lander('Rockbox', 'cyan', 'https://github.com/ryan-specter/Y2-Rockbox', '4.0') +
onward('cyan', 'lxde/', 'One more. You won’t believe this one.', 'A desktop in your pocket.'))

page('lxde/', 'Iridium Full: a Linux desktop on the Y2', 'The Linux desktop is part of Iridium Full, a separate firmware for the Innioasis Y2 for power users, tinkerers and developers. For daily listening, choose RepriseOS or Rockbox instead.', 'cyan',
lead('A desktop in your&nbsp;pocket.', 'The Linux desktop comes with <strong>Iridium Full</strong>, a separate firmware for the Innioasis Y2. It is for power users, tinkerers and developers who want the Y2 to be part iPod, part cyberdeck. If you want a music player for every day, install RepriseOS or Rockbox instead: they boot straight into the player and leave the desktop out of your way.', y2('desktop.png', 480, 360, 'The desktop at the player’s own size: Music, iPod drive, Terminal, Web, Firefox, Y2 Settings')) +
scene('night', '<h2 class="left">The ring moves the&nbsp;pointer.</h2><div class="right big"><p>The ring around the wheel is four buttons: Menu moves the pointer up, Play moves it down, and Previous and Next move it left and right. Hold a button and the pointer speeds up.</p><p>The touch wheel scrolls. A fast turn scrolls three steps at a time. Press Select/OK to click. To drag, hold Select/OK and move with the ring buttons.</p><p>The desktop runs at the screen’s own 480 by 360, so text stays sharp. It is slower than your laptop and far more likely to make somebody on the bus ask what that is.</p></div>') +
scene('orange', '<h2 class="left">The keyboard comes up when you ask&nbsp;it.</h2><div class="right big"><p>Hold Select/OK still for a moment. A small menu opens by the pointer: Secondary click, Type here, Voice input and Leave desktop. Turn the wheel to Type here and press Select/OK.</p><p>A glossy black keyboard slides up from the bottom of the screen, like the tray in the iPod’s Search page. The wheel moves the blue key, Select/OK types it, Previous deletes, Next types a space, and Play changes the set: small letters, capitals, numbers, symbols, then keys such as Enter, Tab and the arrows. Menu puts it away.</p><p>To leave the desktop, hold Menu and Play together for two seconds, or choose Leave desktop.</p></div>') +
scene('lime', '<h2 class="left">It can fill its own&nbsp;iPod.</h2><p class="big right">Inside is Rhythmbox, a music program that knows iPods. The iPod it finds is the one it is running on. Drag a song across, close the desktop, and there it is in the menu.</p>' + strip([
  ('desktop-terminal.png', 480, 360, 'A terminal window showing the December calendar', 'A real terminal, for real terminal people.'),
  ('desktop-files.png', 480, 360, 'The file manager showing the home folder', 'Your files, in a window, on a thing with a headphone jack.')])) +
scene('violet', '<h2 class="off">Or borrow a bigger&nbsp;screen.</h2><p class="big off">On the same Wi-Fi, your computer can open the player’s desktop in a window and use it with a real keyboard. When you’re done, hold Menu and Play for two seconds and the desktop closes. Back on the player, you are at the Iridium menu again.</p>') +
scene('paper', '<h2 class="left" id="get-it">How to get Iridium&nbsp;Full.</h2><div class="right big"><p><strong>Install the Iridium Full firmware.</strong> It is its own package, with the Linux desktop and the developer toolbox included. The preview build is on GitHub now. RepriseOS and Rockbox preview releases are available in Innioasis Updater CE; other firmwares will land in Updater CE later.</p><p><strong>Just want an iPod in your pocket?</strong> Choose RepriseOS or Rockbox in Innioasis Updater CE. They are the recommended picks for everyday listening, and they boot straight into the player with no desktop to look after.</p><p class="updater-actions"><a class="go" href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview 0.9.0</a> <a class="go" href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> <a class="go" href="https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0">Rockbox preview</a> <a class="go" href="../get/#updater">Install steps</a></p><p class="small">Iridium Full is best suited to power users, tinkerers and developers. For everyday listening, choose RepriseOS or Rockbox.</p></div>') +
onward('yellow', 'guide/iridium/', 'Enough looking. Time to hold one.', 'Getting started with it.'))

page('examples/', 'Everyday examples: what to press for the small things', 'Concrete ways to use the player in ordinary life: the train, the kitchen, a friend’s question, a card from a Mac, and a set-up that needs doing again.', 'orange',
lead('Small things, done&nbsp;well.', 'Not a tour of features. A pile of ordinary moments, and what to do in each one.', y2('wheel/cf-open.png', 480, 360, 'The Entertainer open from Cover Flow')) +
'''<section class="poster" data-poster="paper"><div class="read">
<h2>Pick your moment</h2>
<div class="scroll"><table><thead><tr><th>If this is you</th><th>Start here</th></tr></thead><tbody>
<tr><th>On the train, one hand on the rail</th><td><a href="#train">Shuffle Songs, then put it away</a></td></tr>
<tr><th>Cooking in the kitchen</th><td><a href="#kitchen">The speaker by the window</a></td></tr>
<tr><th>Somebody asks what it is</th><td><a href="#guest">The hidden Quick Menu</a></td></tr>
<tr><th>You want Bluetooth, Wi-Fi, FM Radio or Audio Output on any firmware</th><td><a href="#quick">Hold Power for 0.5 s</a></td></tr>
<tr><th>You know the cover, not the title</th><td><a href="#cover">Music, then Cover Flow</a></td></tr>
<tr><th>New music from your computer</th><td><a href="#computer">Plug in, sync, eject</a></td></tr>
<tr><th>A long ride with no signal</th><td><a href="#offline">What works without Wi-Fi</a></td></tr>
<tr><th>A song you only heard once</th><td><a href="#find">Extras, then YouTube Music</a></td></tr>
<tr><th>A card that lived in a Mac</th><td><a href="#card">Set it up again as FAT32</a></td></tr>
<tr><th>You want a different set of rules</th><td><a href="#rockbox">Rockbox, PodBox or RockPod</a></td></tr>
<tr><th>Nothing happens when you turn the wheel</th><td><a href="#hold">Hold may be on. Press Power once to unlock</a></td></tr>
<tr><th>It has stopped answering</th><td><a href="#stuck">Restart it, or wake the USB</a></td></tr>
<tr><th>You would like to begin again</th><td><a href="#again">Keep the music, or erase the card</a></td></tr>
</tbody></table></div>
<p><a href="../progress/">What works so far</a> says, plainly, what goes well on a real Y2 and what doesn’t yet.</p>
</div></section>''' +
day('train', 'yellow', 'The 7:42, one hand on the&nbsp;rail.', 'You don’t want to choose. You want the player to choose. Turn to Shuffle Songs in the first menu, press Select/OK, and put it in your coat. Press Power once to turn Hold on, so the bag strap can’t skip a song. Press Power again to unlock it.',
    ['Music', 'Shuffle Songs', 'Select/OK', 'Power: Hold on'], img('wheel/now-0.png', 480, 360, 'Now Playing: Sugar Plum Fairy from The Nutcracker'), 'bleed') +
day('kitchen', 'cyan', 'Something on while cooking.', 'The speaker in the kitchen has been paired since the week you bought it. Hold Power for 0.5 s (or Menu/Back + Select/OK if opted out), choose Output, pick the speaker and let the screen fade. Menu/Back closes the Quick Menu.',
    ['Hold Power 0.5 s', 'Output', 'your speaker', 'Menu/Back'], img('radio.png', 480, 360, 'Bluetooth and Wi-Fi in the iPod’s Settings'), 'flip') +
day('guest', 'violet', 'Somebody picks it up and asks what it&nbsp;is.', 'No account, no feed and no shop to explain. Hand it over on Now Playing and let them turn the wheel. If they want to see more, hold Power for 0.5 s to open the Quick Menu with USB, Wi-Fi, FM Radio, Bluetooth, Output and Get More.',
    ['Hold Power 0.5 s', 'Get More', 'turn', 'Menu/Back'], img('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu lying over a running iPod'), 'rise') +
day('cover', 'night', 'You remember the sleeve, not the&nbsp;title.', 'It was green, or maybe blue, and there was a planet on it. Open Music, choose Cover Flow, and turn the wheel until the right sleeve faces you. Press Select/OK to open the tracks and play the one you came for.',
    ['Music', 'Cover Flow', 'turn', 'Select/OK'], img('wheel/c-03.png', 480, 360, 'Cover Flow with The Planets in front'), 'bleed') +
day('computer', 'lime', 'The album you ripped at the&nbsp;weekend.', 'Plug in the cable. Your computer calls it an iPod, because that is what it has always known. Open Finder on a Mac, or iTunes on Windows, tick the album and press Apply. When the player says it is safe, eject and unplug.',
    ['Plug in', 'Finder or iTunes', 'Sync', 'Eject'], img('y2-connected.png', 480, 360, 'The player after a sync: OK to Disconnect'), 'flip') +
'''<article class="read">
<h2 id="quick">Bluetooth, Wi-Fi, FM Radio and Audio Output, on any firmware</h2>
<p><strong>Hold Power for 0.5 s.</strong> Default on across iPod classic, RepriseOS, Rockbox, PodBox and RockPod. Turn off <strong>Hold Power for Quick Menu</strong> in <strong>Quick Menu &gt; Advanced</strong> to restore <strong>Menu/Back + Select/OK</strong>. While Hold is on, holding Power opens the Quick Menu with an <strong>Unlock</strong> row at the top. Press Menu/Back to close without stopping your music.</p>
<p>On Rockbox, PodBox and RockPod, the Bluetooth and Wi-Fi add-ons are previews; the Quick Menu keeps every setting within reach. <a href="../guide/rockbox/">Getting started with Rockbox</a> explains more.</p>
<h2 id="offline">What works without Wi-Fi</h2>
<p>Almost everything that makes it a music player. Songs, playlists, Cover Flow, Shuffle Songs, Bluetooth and Rockbox all come from the card in your hand. Wi-Fi is only for the extra shelves and for fetching new music: additions from Extras, a song from YouTube Music. On a long ride through no bars, the player does not even ask.</p>
<h2 id="find">A song you only heard&nbsp;once</h2>
<p>Open Extras, then YouTube Music. The first time, it gives you a short code to type into the page it names on your phone or computer. Then search for what you remember and pick a song.</p>
<p>It arrives in your library with its cover. A whole playlist works too, and becomes a playlist on the iPod. <a href="../everyday/#youtube-music">Every step with a picture.</a></p>
<p>Rockbox, PodBox and RockPod have <a href="../guide/rockbox/">their own getting started guide</a>, because they play folders rather than an iTunes library.</p>
<h2 id="card">The card that came out of a&nbsp;Mac</h2>
<p>Card setup, resets and erases make a Windows-format (FAT32) card. It is at home almost everywhere, including Macs, and it is the only kind Rockbox can read. A Mac card (HFS+) is an experimental option for developers only, under Iridium’s Settings, Developer.</p>
<p>Already set up as a Mac card? Open Settings, Reset, Set up again to make it FAT32. That erases the iPod’s part of the card, so you fill it again afterwards. Everything else on the card stays where it is.</p>
<h2 id="rockbox">Rockbox, PodBox and RockPod</h2>
<p>Apple’s iPod software follows the iPod’s rules, and RepriseOS builds on the same habits. Rockbox follows yours: folders as deep as you like, FLAC and Ogg, an equalizer with more bands than most people have opinions. PodBox and RockPod are two Rockbox forks made for the iPod classic by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a> and <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a>.</p>
<p>Each firmware has its own first-install package: iPod classic, RepriseOS, Rockbox, PodBox and RockPod. A package boots straight into the firmware it carries. Choose the one you want to listen with. <a href="../progress/">What works so far</a> says how far each of them is.</p>
<h2 id="stuck">When it stops&nbsp;answering</h2>
<ol class="steps">
<li><strong>Restart the iPod.</strong> Hold Power for 0.5 s (or Menu/Back + Select/OK if opted out in Advanced), choose Restart iPod, and let it restart. Your music isn’t touched.</li>
<li><strong>Wake the computer connection.</strong> If the computer doesn’t see the player, open the Quick Menu, choose USB, then Connect now. Try another cable too; many cables only carry power. If transfers are slow in Default mode, switch to Alternative USB mode in the same menu. <a href="../troubleshooting/usb/">How to switch</a>.</li>
<li><strong>Still nothing?</strong> Hold Power for about 10 seconds to restart the Y2. Then hold Power for about 1.5 seconds to start it. Nothing on the card is changed.</li>
</ol>
<h2 id="hold">Hold and the power&nbsp;button</h2>
<p>To switch the Y2 on from off, hold <strong>Power</strong> for about 1.5 seconds. A shorter press does nothing.</p>
<p>The Y2 does not have a separate Hold switch. A short press of <strong>Power</strong> does that job. On a lit screen, one short press turns Hold on or off. While Hold is on, the wheel and front buttons are ignored (pocket-safe), while holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top (if you opted out, <strong>Menu/Back + Select/OK</strong> stays ignored while Hold is on). The music keeps playing. Press Power again to unlock the controls.</p>
<p>On a dark screen, a short press of Power only wakes the screen. It does not change Hold. If Hold was on, press Power once to wake the screen and again to unlock the controls. The screen still goes dark by itself after the player’s normal idle timeout, so Power is not a sleep button.</p>
<p>Hold Power for about 10 seconds to restart the Y2 if it stops answering. Then hold Power for about 1.5 seconds to start it.</p>
<h2 id="again">Begin again, with or without the&nbsp;music</h2>
<p>Open Iridium’s Settings, then Reset. <strong>Set up again</strong> runs the questions from the first start, including Wi-Fi with <strong>Choose a Network</strong> or <strong>Don't connect</strong>, and keeps the card, your music and your saved Wi-Fi. <strong>Erase microSD Card</strong> starts with a clean card, asks you to confirm, and means it. The name you chose lives on the card, so a new card starts by asking for it.</p>
<h2>A few more, quickly</h2>
<div class="scroll"><table><thead><tr><th>When you want to</th><th>Do this</th></tr></thead><tbody>
<tr><th>change Bluetooth, Wi-Fi, FM Radio or Audio Output on any firmware</th><td>Hold Power for 0.5 s (or Menu/Back + Select/OK if opted out in Advanced). Pick the setting, press Select/OK, and press Menu/Back to close.</td></tr>
<tr><th>stop your pocket skipping songs</th><td>Press Power briefly to turn Hold on. The wheel and buttons stop responding while music keeps playing. Press Power again to unlock.</td></tr>
<tr><th>unlock the controls or wake a dark screen</th><td>Press Power once to wake a dark screen. If Hold was on, press Power again to unlock the controls.</td></tr>
<tr><th>restart a player that will not answer</th><td>Hold Power for about 10 seconds. Hold Power for about 1.5 seconds to start it.</td></tr>
<tr><th>make it louder</th><td>Turn the wheel while a song plays.</td></tr>
<tr><th>jump to another part of a song</th><td>Press Select/OK while it plays, then turn the wheel.</td></tr>
<tr><th>move your music to another Y2</th><td>Move the card. Your songs, playlists, settings and name go with it.</td></tr>
<tr><th>choose the firmware you want to live with</th><td>Install RepriseOS, Rockbox, PodBox, RockPod, iPod classic or Iridium Full as its own package. RepriseOS and Rockbox are the recommended daily picks.</td></tr>
<tr><th>listen to FM radio</th><td>Plug in 3.5 mm headphones (the antenna), open the Quick Menu, and choose <strong>FM Radio &gt; On</strong> or <strong>Alt</strong>.</td></tr>
<tr><th>record your voice</th><td>Not yet. <a href="../ipod-classic/#not-yet">Where Voice Memos stands</a>.</td></tr>
</tbody></table></div>
<p>Want the story rather than the recipe? <a href="../days/">A week with it</a> has seven ordinary days, and <a href="../guide/">Getting started</a> starts from an empty card. For the full button table, menu map or picture walkthrough, see <a href="../controls/">every button</a>, <a href="../finding-your-way/">finding your way around</a> and <a href="../everyday/">everyday tasks</a>.</p>
</article>''' +
onward('cyan', 'guide/', 'None of this is any use on an empty card.', 'Getting started'))

def repriseos_usage(up):
    """The iPod classic wheel and everyday use, transposed to the Y2 and shown with RepriseOS screens."""
    return '''<h2 id="wheel">The wheel and buttons in RepriseOS</h2>
<p>RepriseOS runs on the iPod classic, so its menus use Apple’s names for the buttons. On the Y2 they are the same wheel and buttons, drawn with the glyphs printed on this player.</p>''' + wheel_map('wheel/main-0.png', 'The silver Innioasis Y2 showing the RepriseOS main menu') + '''
<div class="scroll"><table><thead><tr><th>iPod classic</th><th>On the Y2</th><th>What it does in RepriseOS</th></tr></thead><tbody>
<tr><th><kbd>Scroll wheel</kbd></th><td><kbd>Turn the wheel clockwise or counter-clockwise</kbd></td><td>Moves down or up a list. While a song plays, louder or quieter.</td></tr>
<tr><th><kbd>Select</kbd></th><td>''' + glyph_key('ok', 'Select/OK') + '''</td><td>Opens the line or plays the song. Hold it for the song’s menu. On Now Playing, it shows the place in the song, then the stars, then shuffle.</td></tr>
<tr><th><kbd>Menu</kbd></th><td>''' + glyph_key('back', 'Menu/Back') + '''</td><td>One step back. Hold it for the main menu.</td></tr>
<tr><th><kbd>Previous</kbd></th><td>''' + glyph_key('prev', 'Previous') + '''</td><td>The song from the start. Twice: the song before. Hold it to wind back.</td></tr>
<tr><th><kbd>Next</kbd></th><td>''' + glyph_key('next', 'Next') + '''</td><td>The next song. Hold it to wind forward.</td></tr>
<tr><th><kbd>Play / Pause</kbd></th><td>''' + glyph_key('play', 'Play/Pause') + '''</td><td>Plays, pauses, and plays on. Hold it to pause and darken the screen. The next press on any button wakes it.</td></tr>
<tr><th><kbd>Volume</kbd> on the side</th><td><kbd>Volume</kbd> buttons</td><td>Louder or quieter, on any screen.</td></tr>
</tbody></table></div>
<p>RepriseOS has the same main menu rows as the iPod classic, plus Get More and YouTube Music in Extras. Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) to open the Quick Menu over any screen.</p>

<h2 id="music">Your music</h2>
<p>Open Music to find your songs. Artists, Albums, Songs, Genres and Playlists are the rows you know. Cover Flow turns the covers; Search finds a song by its name.</p>''' + strip([
    ('guide/os-music.png', 480, 360, 'The Music menu in RepriseOS, Artists chosen', 'Open Music, then Artists. Turn the wheel to move, press Select/OK to open.'),
    ('guide/os-artists.png', 480, 360, 'A list of artists, Antonio Vivaldi chosen', 'Turn to the artist. Press Select/OK.'),
    ('guide/os-songs.png', 480, 360, 'Four songs by this artist, Spring chosen', 'Turn to the song. Press Select/OK.'),
    ('guide/os-playing.png', 480, 360, 'Spring on the Now Playing screen, with its cover', 'It plays. The wheel is the volume now.'),
], up + 'assets/') + '''
<p>Cover Flow and Playlists work the same way: open the row, turn the wheel, press Select/OK.</p>''' + strip([
    ('guide/os-coverflow.png', 480, 360, 'Cover Flow in RepriseOS: record covers side by side', 'Cover Flow in Music.'),
    ('guide/os-playlists.png', 480, 360, 'Playlists in RepriseOS: Kitchen, Sunday Morning and On-The-Go', 'Playlists in Music.'),
], up + 'assets/') + '''

<h2 id="playing">While a song plays</h2>
<p>The wheel sets the volume. Press Select/OK once and the wheel moves through the song; press it again and the wheel sets the stars; once more and the wheel sets shuffle. Hold Select/OK for the song’s menu, for example to put it on a playlist.</p>''' + strip([
    ('guide/os-position.png', 480, 360, 'Now Playing with a small mark on the line that shows the place in the song', 'One press on Select/OK: the place in the song.'),
    ('guide/os-stars.png', 480, 360, 'The same screen with five dots below the cover', 'The second press: the stars.'),
    ('guide/os-shuffle.png', 480, 360, 'The same screen with a switch for shuffle: Off, Songs, Albums', 'The third press: shuffle.'),
], up + 'assets/') + '''
<p>Shuffle Songs in the main menu plays everything, mixed. To add songs to <span class="nb">On-The-Go</span>, hold Select/OK on a song and choose <strong>Add to On-The-Go</strong>. <a href="''' + up + '''everyday/#playlist">Every step with a picture.</a></p>

<h2 id="settings">Settings, Extras and the lock</h2>
<p>Settings has Backlight, Brightness, EQ, Sound Check, Clicker, Appearance, Language, Wi-Fi and Bluetooth, and lists for what the main menu shows. Extras holds Clocks, Calendars, Contacts, Alarms, Games, Apps, Get More, YouTube Music, Notes, Screen Lock and Stopwatch.</p>
<h3 id="backlight">How long the screen stays lit</h3>
<p><strong>Backlight</strong> in Settings decides how long the screen light stays on after the last press: Off, 2, 5, 10, 20 or 30 seconds, or Always On. A new player starts at 10 seconds. <strong>Brightness</strong> is a separate slider for how bright the light is. The iPod remembers both; Iridium’s own menu and screens take the last settings your iPod used.</p>''' + lock_pic('lock-repriseos-timeout.png', 'radio.png', 'Settings > Backlight in RepriseOS with the timeout choices', 'Backlight: how long the screen stays lit.', up=up + 'assets/') + lock_pic('lock-repriseos-brightness.png', 'guide/os-playing.png', 'Settings > Brightness in RepriseOS with the brightness slider', 'Brightness: how bright the screen light is.', up=up + 'assets/') + '''
<h3 id="combination">Screen Lock: a four-number combination</h3>
<p><strong>Screen Lock</strong> in Extras is the four-number combination lock. Choose four numbers, type them again to confirm, then choose Lock. Remember them: Iridium asks for the same four, so nobody walks around the lock by leaving the iPod. If you forget them, the only way back is to install the player again. Screen Lock and Hold do different jobs: Hold locks the buttons while you listen, Screen Lock keeps other people out of your library.</p>''' + lock_pic('lock-repriseos-screenlock.png', 'classic-lock.png', 'The Screen Lock combination screen in RepriseOS with its number wheel', 'Screen Lock: four numbers keep others out of your library.', up=up + 'assets/') + '''
<h3 id="lockscreen">A lock screen screensaver: the Lock Screen extension</h3>
<p>Hold can turn the screen into a lock screen you can look at. Install the <a href="https://repriseos.com/extensions/lock-screen"><strong>Lock Screen</strong> extension by Dr.RetroMod</a> (in the RepriseOS extension catalogue; on the player, Get More... has extensions, and the RepriseOS Installer app on a computer installs them too). With it, Hold on shows a clock in a style and colour you choose, the date, and the song that is playing with its cover and a progress bar. Hold off returns you to the screen where you were.</p>
<p>It makes a calm screensaver to leave while the player charges or sits in a dock, and on the go you can wake the screen to look at it without unlocking: press Power once to light it, and press Power again to unlock. <strong>Settings &gt; Appearance &gt; Lock Screen</strong> has the choices: clock style (Segment, Thin, Dots or Analog), colour and background, what the song line shows, and what unlocking does, for example <strong>Light on Unlock</strong> or <strong>Stay While Playing</strong>.</p>''' + lock_pic('lock-repriseos-lockscreen.png', 'guide/os-playing.png', 'The RepriseOS Lock Screen extension showing the Segment clock 10:01 AM, the date Tuesday, December 22, and Switch Hold off to unlock', 'The Lock Screen extension: clock, date and unlock prompt.', up=up + 'assets/') + warn('The lock screen add-on', '<strong>The Lock Screen extension has a known problem today.</strong> Leaving it crashed RepriseOS, so our package does not bring it until that is put right.', up) + warn('The clock on the lock screen', '<strong>The lock screen clock has a known problem today.</strong> With Hold on, an older picture can hide the clock. A repair is built and goes onto the player next.', up) + '''
''' + strip([
    ('guide/os-extras.png', 480, 360, 'Extras in RepriseOS with Clocks, Calendars, Contacts, Alarms, Games, Apps, Get More and YouTube Music', 'Extras.'),
    ('radio.png', 480, 360, 'Settings in RepriseOS with Bluetooth and Wi-Fi in the list', 'Settings, with Bluetooth and Wi-Fi between Appearance and Audiobooks.'),
], up + 'assets/') + '''
<p>Wi-Fi and Bluetooth are also in the Quick Menu. Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>), choose Wi-Fi or Bluetooth, and press Select/OK.</p>

<h2 id="cable">On the cable</h2>
<p>Plug the player into your computer and it sees an iPod. These three screens tell you when to wait and when to unplug.</p>''' + strip([
    ('guide/os-connected.png', 480, 360, 'The player’s screen: Connected. Eject before disconnecting', 'Connected.'),
    ('guide/os-syncing.png', 480, 360, 'The player’s screen: Synchronizing. Do not disconnect', 'Synchronizing.'),
    ('y2-connected.png', 480, 360, 'The player’s screen: OK to Disconnect', 'OK to Disconnect.'),
], up + 'assets/') + '''
<p>On a Mac you copy in Finder, on Windows in iTunes or Apple Devices. <a href="''' + up + '''sync/">Your music</a> has the steps for each computer.</p>
'''

def ipod_guide(slug, name, colour, line, get_more, ytm):
    """The guide for one of the two firmwares with the iPod's own menus. `get_more` and `ytm` say where the shelf and YouTube Music are."""
    page('guide/%s/' % slug, 'Getting started with %s on the Y2' % name, 'From an empty memory card to your own music in your ears: how the first start goes on the Innioasis Y2 with %s.' % name, colour,
guide_lead(slug, name, line, 'onboard-card.png', 480, 360, 'New microSD Card: the Y2 asks whether to set up this card for your iPod') +
'''<article class="read">
''' + card_out(name, '../../') + card_in(('RepriseOS’s extensions and ' if slug == 'repriseos' else '') + 'Iridium’s own extras') + emulator_note() + '''
<h2>It asks your name</h2>
<p>Press Select/OK for <strong>Set Up</strong>. Enter your name, then your iPod’s name, turning the wheel through the letters. Play switches character sets, Previous deletes, and Next finishes.</p>
<h2>It sets up the card</h2>
<p>The player formats the card as FAT32 (readable by Windows, Linux and macOS), keeping only the small space Linux needs and giving the rest to your iPod. Cards over 2 TiB use GPT with the vPod side capped at 2 TiB. Nothing is erased until you confirm <strong>Erase and Restart</strong>.</p>
<p>HFS+ (Mac format) is an experimental option for developers under Iridium’s Settings, Developer.</p>
<h2>Wi-Fi can wait</h2>
<p>Select is <strong>Choose a Network</strong>. Menu is <strong>Don't connect</strong>. If you join, pick your network and type the password with the wheel: Play switches character sets, Previous deletes, and Next finishes.</p>
<p>If online, the player may offer a newer firmware version: Select installs it, Menu keeps this version, and a failed download offers <strong>Try Again</strong>.</p>
<h2>It becomes an iPod</h2>
<p>The iPod asks for your language (Iridium’s own setup screens are English only for now). Then plug into <a href="../../sync/">your computer</a> or fetch songs with <a href="../../everyday/#youtube-music">YouTube Music</a>.</p>''' + usb_slow('../../') + '''
<h2>The Quick Menu</h2>
<p><strong>Hold Power for 0.5 s</strong> on any screen (with or without releasing; default on; opt out in <strong>Quick Menu &gt; Advanced &gt; Hold Power for Quick Menu</strong> to restore <strong>Menu/Back + Select/OK</strong>). When opened while Hold is on, an <strong>Unlock</strong> row sits at the top. Bluetooth, Wi-Fi, FM Radio, Audio Output and USB live here. Press Menu/Back to close it without stopping your music.</p>
</article>''' +
scene('lime', '<h2 class="left">The screens you will&nbsp;see.</h2>' + strip([
  ('onboard-card.png', 480, 360, 'New microSD Card, with the choices Not Now and Set Up', '<strong>You put the card in.</strong> The player asks before it erases anything.'),
  ('onboard-erase.png', 480, 360, 'Set Up microSD Card, with the choices Cancel and Erase and Restart', '<strong>It asks once more.</strong> Nothing is erased until you choose Erase and Restart.'),
  ('classic-language.png', 640, 480, 'The iPod’s Welcome page with a list of languages', '<strong>The iPod starts.</strong> The first time, it asks for its language.'),
  ('wheel/main-0.png', 480, 360, 'The iPod’s main menu, with Music chosen', '<strong>And here is its menu.</strong> From now on, the player starts here.'),
  ('y2-connected.png', 480, 360, 'The Y2 after syncing with a Mac: OK to Disconnect', '<strong>Plug it in.</strong> Your computer sees an iPod.')], '../../assets/') + CAPTION_NOTE) +
scene('orange', '<div class="left"><h2>Behind the&nbsp;door.</h2><p class="big">Hold Power for 0.5 s (or Menu/Back + Select/OK if opted out in Advanced) to open the Quick Menu over whatever is running: FM Radio, USB, Wi-Fi, Bluetooth, Audio Output or Restart iPod.</p><p><strong>FM Radio</strong> offers <strong>Off</strong>, <strong>On</strong> (native Radio screen), <strong>Alt</strong> (Iridium Classic Radio player) and <strong>Online Station Info</strong> with 3.5 mm headphones plugged in. Voice Memos can’t record yet. <a href="../../ipod-classic/#not-yet">Where both stand</a>.</p></div><div class="right">' + img('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu', up='../../assets/') + '</div>') +
'''<article class="read">
''' + (repriseos_usage('../../') if slug == 'repriseos' else '') + '''
<h2>A little later</h2>
<h3>Get More</h3>
<p>''' + get_more + '''</p>
<h3>A song you don’t own yet</h3>
<p>''' + ytm + ''' The first time, it shows you a short code. Type it into the page it names, on your phone or computer, and you’re signed in everywhere on the player. Search for a song, press Select/OK, and it arrives in your library with its cover. <a href="../../everyday/#youtube-music">Every step with a picture.</a></p>
<h3 id="lock">Hold, Screen Lock and the screen light</h3>
<p>Power on the Y2 does the job of the iPod’s Hold switch: on a lit screen a short press locks the controls, and a second press unlocks them. On a dark screen the first press only lights it; the next press while it is lit locks or unlocks. While Hold is on a padlock shows in the status bar, and the wheel and buttons do nothing, but the music keeps playing. <strong>Screen Lock</strong> in Extras is different: a four-number combination that keeps other people out of your library. Choose four numbers, type them again to confirm, then choose Lock. Remember them: Iridium asks for the same four. If you forget them, the only way back is to install the player again. We mean that kindly.</p>
<p>Settings has <strong>Backlight</strong> (Off, 2, 5, 10, 20 or 30 seconds, or Always On; a new player starts at 10 seconds) and <strong>Brightness</strong>. The screen light goes off by itself after the time you set, locked or not. Your firmware remembers both; Iridium’s own menu takes the last ones it used.</p>
''' + (lock_pic('lock-repriseos-lockicon.png', 'radio.png', 'The RepriseOS status bar with its padlock while Hold is on', 'The padlock shows that Hold is on.') if slug == 'repriseos' else lock_pic('lock-classic-timeout.png', 'radio.png', 'Settings > Backlight in iPod classic with the timeout choices', 'Backlight in iPod classic.') + lock_pic('lock-classic-lockicon.png', 'classic-lock.png', 'The iPod classic status bar with its padlock while Hold is on', 'The padlock shows that Hold is on.')) + '''
<h3 id="music-on">Which programs sync an iPod?</h3>
<p>RepriseOS and iPod classic both show your computer an iPod, so the programs made for one still sync it:</p>
<ul>
<li><strong>On a Mac:</strong> the Music app keeps your songs and <strong>Finder</strong> copies the ones you choose onto the iPod. An older Mac uses iTunes for both.</li>
<li><strong>On Windows:</strong> <strong>iTunes</strong>, or <strong>Apple Music</strong> with <strong>Apple Devices</strong>.</li>
<li><strong>On Linux:</strong> <strong>Rhythmbox</strong>, or copy files into the iPod’s <strong>Music</strong> folder like a memory stick.</li>
</ul>
<p><a href="../../sync/">Your music</a> walks through each computer, and <a href="../../progress/">What works so far</a> says which ones have been used on a Y2. Rockbox, PodBox and RockPod are different: they need no sync program. <a href="../rockbox/">Getting started with Rockbox</a> shows how they work.</p>
''' + EVERY_FIRMWARE('../../') + '''
</article>''' +
onward('cyan', '../../sync/', 'Silence is nice. Music is nicer.', 'Plug it in.'), head=route('guide', slug))

def EVERY_FIRMWARE(up):
    """What is the same whichever firmware is on the player: the buttons, Hold, and the way out when something sticks."""
    return '''<h2>Which button does what</h2>
<p>Here is the short list. For every press, long press and screen, see <a href="%scontrols/">every button</a>, <a href="%sfinding-your-way/">finding your way around</a> and <a href="%severyday/">everyday tasks step by step</a>.</p>
<div class="scroll"><table><thead><tr><th>You do this</th><th>And this happens</th></tr></thead><tbody>
<tr><th>Turn the wheel</th><td>Up and down the list. Faster thumb, bigger steps.</td></tr>
<tr><th>Select/OK</th><td>Open it, or say yes.</td></tr>
<tr><th>Menu</th><td>One step back.</td></tr>
<tr><th>Hold Power for 0.5 seconds (with or without releasing)</th><td>Opens the Quick Menu on every firmware (default on). When opened while Hold is on, an <strong>Unlock</strong> row sits at the top. Opt out in <strong>Quick Menu &gt; Advanced &gt; Hold Power for Quick Menu</strong> to restore <strong>Menu/Back + Select/OK</strong>.</td></tr>
<tr><th>Power, held for about 1.5 seconds, while off</th><td>Switches the Y2 on. A shorter press does nothing.</td></tr>
<tr><th>Power, briefly on a lit screen</th><td>Locks or unlocks the controls: it turns Hold on or off. Hold on ignores the wheel and front buttons (pocket-safe), so your pocket can’t skip songs; holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top (if you opted out, <strong>Menu/Back + Select/OK</strong> stays ignored while Hold is on). The music keeps playing. While Hold is on, a padlock shows in the status bar. Press Power again to unlock.</td></tr>
<tr><th>Power, briefly on a dark screen</th><td>Wakes the backlight only. It does not change Hold. If Hold was on, the padlock is there when the screen lights: press Power again while it is lit to unlock the controls.</td></tr>
<tr><th>Power, held for about 10 seconds</th><td>Restarts the Y2 if it stops answering. Hold Power for about 1.5 seconds to start it.</td></tr>
<tr><th>Previous, Next and Play together</th><td>Switches the picture between small and sharp, and large.</td></tr>
</tbody></table></div>
<h2 id="hold">Hold, the lock icon and the screen light</h2>
<p>To switch the Y2 on from off, hold <strong>Power</strong> for about 1.5 seconds. A shorter press does nothing.</p>
<p>The Y2 does not have a separate Hold switch. A short press of <strong>Power</strong> does that job. On a lit screen, one short press locks the controls: Hold is on. The wheel and front buttons are ignored (pocket-safe), while holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top (if you opted out, <strong>Menu/Back + Select/OK</strong> stays ignored while Hold is on); music keeps playing, and a padlock shows in the status bar. Press Power again to unlock the controls.</p>
<p>On a dark screen, the first short press of Power only wakes the backlight. It does not change Hold. If Hold was on, the padlock is there when the screen lights: press Power again while it is lit to unlock. If Hold was off, that press only wakes the screen, and the next press while it is lit locks the controls. The backlight goes dark by itself after the time in your firmware’s settings, so Power is not a sleep button.</p>
<p><strong>The padlock in the status bar.</strong> While Hold is on, RepriseOS and iPod classic show a small padlock in the top status bar. Rockbox, PodBox and RockPod show a padlock in the theme’s status area on the Now Playing screen: a gold padlock in Rockbox’s usual theme, and other themes draw their own. On a real iPod classic the Hold switch is on the top edge, and the same padlock shows in the status bar while it is on. On the Y2, Power does that job.</p>
<h3 id="light">Change the backlight time or brightness</h3>
<p>The screen light is never set to stay on by itself. It goes off after the time in your firmware’s own settings: 10 seconds at first on RepriseOS and iPod classic, and 5 seconds at first on Rockbox. The firmware keeps its own timeout and brightness. Iridium’s own menu and screens take the last ones your firmware used, so the player behaves the same way outside the iPod menus too.</p>
<div class="scroll"><table><thead><tr><th>Firmware</th><th>Where to change it</th></tr></thead><tbody>
<tr><th>RepriseOS</th><td><strong>Settings &gt; Backlight</strong>: Off, 2, 5, 10, 20 or 30 seconds, or Always On. <strong>Settings &gt; Brightness</strong>: a slider for the light level.</td></tr>
<tr><th>iPod classic (2.0.5)</th><td>The same rows in the same places: <strong>Settings &gt; Backlight</strong> and <strong>Settings &gt; Brightness</strong>.</td></tr>
<tr><th>Rockbox, PodBox, RockPod</th><td><strong>Settings &gt; General Settings &gt; Display &gt; LCD Settings</strong>: <strong>Backlight</strong> (Never, Always or 1 to 90 seconds), <strong>Brightness</strong>, <strong>Backlight (While Plugged In)</strong> and <strong>Backlight on Hold</strong>. PodBox and RockPod are Rockbox forks; if a row sits under another heading there, look in Settings for Display or LCD Settings.</td></tr>
</tbody></table></div>
<h2>When something goes wrong</h2>
<p><strong>It stopped answering.</strong> Open the Quick Menu (hold Power for 0.5 s, or Menu/Back + Select/OK if opted out), then choose Restart iPod. Your music isn’t touched. If that doesn’t help, hold Power for about 10 seconds to restart the Y2, then hold Power for about 1.5 seconds to start it.</p>
<p><strong>The computer doesn’t see it.</strong> Open the Quick Menu, choose USB, then Connect now. Then try another cable; many cables only carry power.</p>
<p><strong>Transfers feel slow in Default USB mode?</strong> Switch to Alternative USB mode in the Quick Menu, under USB. <a href="%stroubleshooting/usb/">How to switch, and what to expect</a>. <a href="%stroubleshooting/">Troubleshooting</a> covers the rest.</p>
<p><strong>You’d like to begin again.</strong> Iridium’s Settings, Reset. <strong>Set up again</strong> runs the first-start questions and keeps your music. <strong>Erase microSD Card</strong> does not, and it will make sure you meant it.</p>''' % (up, up, up, up, up)

page('guide/', 'Getting started: which firmware is on your Y2?', 'Getting started with an Innioasis Y2: choose RepriseOS, Rockbox, iPod classic, PodBox, RockPod or Iridium Full, and see only the steps for that one.', 'yellow',
'''<section class="poster lead ask"><div class="in"><h1 class="left">Getting started.</h1><div class="right"><h2 id="pick">''' + QUESTION + '''</h2><p class="big">Pick it, and you see only what belongs to it.</p></div></div></section>
''' + pick_wall(lambda slug: slug + '/') +
'''<article class="read">
''' + emulator_note() + usb_slow('../') + '''
<h2 id="new">Brand new to MP3 players?</h2>
<p>An iPod is a small player that keeps your music in its memory and plays it through headphones or a speaker. No phone, no account and no internet are needed once the songs are on it.</p>
<div class="scroll"><table><thead><tr><th>Word</th><th>What it means on the player</th></tr></thead><tbody>
<tr><th>A song (track)</th><td>One music file, for example an MP3. The player lists it by its title, artist and album.</td></tr>
<tr><th>An album</th><td>A group of songs that came out together, with a cover picture. Open Albums to see the covers.</td></tr>
<tr><th>An artist</th><td>The band or the singer. Open Artists to find all their albums.</td></tr>
<tr><th>A playlist</th><td>Your own list of songs in your own order. On RepriseOS and iPod classic you add songs to <span class="nb">On-The-Go</span> and save it under a name; in Rockbox you add songs to a named playlist.</td></tr>
<tr><th>The library</th><td>The list of every song that RepriseOS and iPod classic keep. A computer syncs into it. Rockbox does not need one: it plays the folders on the card as they are.</td></tr>
<tr><th>A sync</th><td>One program on the computer putting chosen music onto the player and updating its list. On a Mac it is Finder with the Music app; on Windows iTunes or Apple Music with Apple Devices; on Linux Rhythmbox. Rockbox users simply copy folders instead.</td></tr>
<tr><th>The wheel</th><td>Turn it to move through a list, press Select/OK in the middle to open a line. Menu/Back goes back. Play/Pause starts and stops the music.</td></tr>
</tbody></table></div>
<h3>Four everyday moments</h3>
<ul>
<li><strong>The commute.</strong> Open Shuffle Songs (every firmware has one) and press Select/OK. Then press Power once: Hold is on, so the strap in your bag cannot skip songs. Press Power again to unlock.</li>
<li><strong>The kitchen.</strong> Connect your speaker with Bluetooth once, then play an album through it. The screen darkens by itself after a few seconds; the music keeps playing.</li>
<li><strong>The old laptop.</strong> Your songs are in iTunes, the Music app or just folders on the laptop. Plug in the cable and copy them over. On RepriseOS and iPod classic the player says Connected, then Synchronizing while it works. Eject it before you unplug.</li>
<li><strong>The present.</strong> Hand the player to somebody who has never used one: they turn the wheel, press Select/OK, and press Power once to lock it before it goes in a pocket.</li>
</ul>
<h2>Nothing on it yet?</h2>
<p>Take RepriseOS if you like the iPod’s own menus, or Rockbox if you like your own folders. Both are in Innioasis Updater CE. <a href="../get/">How to get it</a> shows all six and how to install them.</p>
<h2 id="card">What happens to the memory card</h2>
<p>The microSD card goes into the player last, when the new firmware has started and asks for it. <strong>A new card is erased then</strong>, so copy everything you want to keep off it. The player prepares the card for your iPod by itself: its own Linux system keeps only the space it needs for its programs, and the rest goes to your iPod. The <a href="iridium/">Iridium Full guide</a> explains the split when you want to change it.</p>
<p>A card that already holds a vPod is not erased. It starts as you left it.</p>
''' + EVERY_FIRMWARE('../') + '''
</article>''' +
onward('cyan', 'get/', 'Not installed yet?', 'How to get it.'), head=route('guide'))

ipod_guide('repriseos', 'RepriseOS', 'pink', 'A player, an empty memory card, a cable and about an hour. Put the kettle on.',
  'Open Extras and then Get More. It’s a shelf of games, small apps and additions. Read the page, press Select/OK, watch the bar fill. If the iPod has to restart to finish, it asks you first. The same shelf is in Iridium’s menu.',
  'Open Extras, then YouTube Music. In newer versions it is one step further in, under Apps.')
ipod_guide('ipod-classic', 'iPod classic', 'lime', 'A player, an empty memory card, a cable and about an hour. Then it is 2009 again.',
  'Open the Quick Menu and then Get More. It’s a shelf of games. Read the page, press Select/OK, watch the bar fill. If the iPod has to restart to finish, it asks you first. The same shelf is in Iridium’s menu.',
  'YouTube Music is in the Quick Menu.')

page('guide/iridium/', 'Getting started with Iridium Full on the Y2', 'After Iridium Full is installed: the memory card, the questions, and then Iridium’s own menu with the Linux desktop.', 'violet',
guide_lead('iridium', 'Iridium Full', 'The same questions as everywhere else. At the end you stand in Iridium’s own menu, with every firmware and a Linux desktop behind it.', 'iridium-dark-home.png', 480, 360, 'Iridium’s menu on the Y2') +
'''<article class="read">
''' + card_out('Iridium Full', '../../') + card_in('RepriseOS’s extensions, Rockbox’s add-ons, the desktop and Iridium’s own extras', split=True) + emulator_note() + '''
<h2>Name, card, Wi-Fi</h2>
<p>Press Select/OK for <strong>Set Up</strong>. The player asks your name, a name for your iPod and how much of the card belongs to it. Nothing is erased until you choose <strong>Erase and Restart</strong>. After the restart, Select is <strong>Choose a Network</strong> and Menu is <strong>Don't connect</strong>. These questions are in English only for now.</p>
<h2>You are in Iridium’s menu</h2>
<p>With the other packages the player goes straight into its firmware. This one stops here and lets you choose: a firmware, the Linux desktop, Get More or Settings.</p>
''' + warn('Start an iPod firmware from Iridium Full', '<strong>Starting an iPod firmware from here has a known problem.</strong> If you want one of them every day, install the package made for it.', '../../') + '''
<h2>Open the desktop</h2>
<p>Choose the desktop in the menu. The ring around the wheel moves the pointer, the wheel scrolls, and Select/OK clicks. To come back, hold Menu and Play together for two seconds. <a href="../../lxde/">More about the desktop</a>.</p>
''' + EVERY_FIRMWARE('../../') + '''
</article>''' +
onward('cyan', '../../lxde/', 'A computer for your shirt pocket.', 'See the desktop.'), head=route('guide', 'iridium'))

page('guide/rockbox/', 'Getting started with Rockbox on the Y2', 'After Rockbox is installed: set up the card for Windows or Linux, put songs on as files, and play them from the folders you already keep.', 'orange',
guide_lead('rockbox', 'Rockbox', 'Same player, same card questions, then a different way of listening: folders, files, and the wheel. This is the stable Rockbox 4.0 for the iPod classic.', 'rockbox-audio.png', 480, 360, 'A song playing in Rockbox') +
'''<article class="read">
''' + card_out('Rockbox', '../../') + card_in('Rockbox’s add-ons and Iridium’s own extras') + emulator_note() + '''
<h2>Name, card, Wi-Fi</h2>
<p>Press Select/OK for <strong>Set Up</strong>. Enter your name, then your iPod’s name: Play switches character sets, Previous deletes, Next finishes. The card is formatted FAT32 (cards over 2 TiB use GPT with the vPod side capped at 2 TiB); nothing is erased until you choose <strong>Erase and Restart</strong>.</p>
<p>Setup screens are English only for now; choose Rockbox’s language later in its own settings.</p>
<h2>Wi-Fi can wait</h2>
<p>Select is <strong>Choose a Network</strong>. Menu is <strong>Don't connect</strong>. If online, it may offer newer Rockbox: Select installs, Menu keeps this version, and a failed download offers <strong>Try Again</strong>.</p>
<h2>Rockbox opens</h2>
<p>The apple is gone. You get Rockbox’s own menu. Open Files, walk to a folder, press Select/OK, and a song starts. There is no iTunes library to wait for.</p>
<h2 id="wheel">The wheel and buttons in Rockbox</h2>
<p>Rockbox runs on the iPod classic, so its manual uses Apple’s names for the buttons. On the Y2 they are the same wheel and buttons, drawn with the glyphs printed on this player.</p>
''' + wheel_map() + '''
<div class="scroll"><table><thead><tr><th>Rockbox manual</th><th>On the Y2</th><th>What it does in Rockbox</th></tr></thead><tbody>
<tr><th><kbd>Scroll wheel</kbd></th><td><kbd>Turn the wheel clockwise or counter-clockwise</kbd></td><td>Moves down or up a list. While a song plays, louder or quieter.</td></tr>
<tr><th><kbd>Select</kbd></th><td>''' + glyph_key('ok', 'Select/OK') + '''</td><td>Opens the line or plays the song. Hold it for the context menu. On a song, back to the list.</td></tr>
<tr><th><kbd>Menu</kbd></th><td>''' + glyph_key('back', 'Menu/Back') + '''</td><td>The main menu. Hold it for the quick screen.</td></tr>
<tr><th><kbd>Left / Previous</kbd></th><td>''' + glyph_key('prev', 'Previous') + '''</td><td>One step back. On a song, the song from the start; twice for the song before.</td></tr>
<tr><th><kbd>Right / Next</kbd></th><td>''' + glyph_key('next', 'Next') + '''</td><td>Opens the line, like Select/OK. On a song, the next song.</td></tr>
<tr><th><kbd>Play / Pause</kbd></th><td>''' + glyph_key('play', 'Play/Pause') + '''</td><td>Plays or pauses. On the quick screen, Select/OK closes it and the wheel sets the volume.</td></tr>
</tbody></table></div>
<p>In a setting, turning the wheel changes the value and Select/OK accepts it. When Rockbox asks for a word, turn the wheel to the letter, Previous and Next move one letter left or right, and Select/OK takes it. Hold Previous or Next to read a name that runs off the screen.</p>
<div class="shots three">''' + img('guide/rb-main.png', 480, 360, 'The main menu of Rockbox with Files, Database, Resume Playback, Settings, Recording, Playlists, Plugins, System and Shortcuts', up='../../assets/', cap='The main menu. Menu/Back always brings you here; hold it for the quick screen.') + img('guide/rb-playing.png', 480, 360, 'A song playing in Rockbox: cover, names and time', up='../../assets/', cap='While a song plays, the wheel is the volume and Select/OK goes back to the list.') + img('guide/rb-quick.png', 480, 360, 'The quick screen in Rockbox with Shuffle on the left and Repeat on the right', up='../../assets/', cap='Hold Menu/Back for the quick screen. Previous and Next change the settings; Select/OK closes it.') + '</div>' + CAPTION_NOTE + '''
<h2 id="new">New to a music player?</h2>
<p>Rockbox plays the music files you copy onto the card: MP3, and FLAC, Ogg and more. It does not need a library or a sync program. Your folders are the menus: one folder for an artist, one inside for an album, the songs inside that. A playlist is a list of songs in the order you want: hold Select/OK on a song and choose <strong>Add to Playlist</strong>. <a href="../../everyday/#playlist">Every step with a picture.</a></p>
<h2>Put music on it, with no iTunes</h2>
''' + rockbox_music('../../') + '''
<p><strong>Which program syncs with Rockbox?</strong> None is needed. iTunes, Finder’s iPod sync, Apple Devices and Rhythmbox are made for an iPod library (RepriseOS and iPod classic). For Rockbox, PodBox and RockPod, plug in the cable and copy folders from Finder on a Mac, File Explorer on Windows or a file manager on Linux, like a USB stick.</p>
<h2 id="theme">Make it yours with a theme</h2>
<p>Rockbox themes for iPod classic are at <a href="https://themes.rockbox.org/index.php?target=ipod6g">themes.rockbox.org</a>. Pick one and download its zip file.</p>
<p><strong>How to install a theme.</strong> Unzip the theme. Inside is a folder called <code>.rockbox</code>. Copy what is in each of its folders into the folder of the same name in <code>.rockbox</code> on the player. Never replace a whole folder: Rockbox itself is in there. Eject the drive. On the player, open Settings, then Theme Settings, then Browse Theme Files, and pick your new theme. <a href="../../everyday/#theme">Every step with a picture.</a></p>
<p><strong>On a Mac:</strong> Finder hides folders that start with a dot. Press <strong>Command + Shift + .</strong> (the full stop key) in Finder to show hidden files and folders. Press the same keys again to hide them.</p>
<p><strong>On Linux:</strong> The <code>.rockbox</code> folder is hidden. Turn on hidden files in your file manager first: choose <strong>Show Hidden Files</strong> from the View menu, or press <strong>Ctrl + H</strong> in most file managers.</p>
<h2>Bluetooth, Wi-Fi and Audio Output are in the Quick Menu</h2>
<p><strong>YouTube Music is in Rockbox, too.</strong> Open Plugins, then Applications, then youtube_music. Find a song, and it lands on the card. <a href="../../everyday/#youtube-music">Every step.</a></p>
<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> They stand in the same place and may still change, and not every Rockbox build carries them yet. All of them wear whatever theme you chose.</p>
<p><strong>The Quick Menu always works.</strong> Hold <strong>Power</strong> for 0.5 s on any screen (with or without releasing; default on; opt out in <strong>Quick Menu &gt; Advanced</strong> to restore <strong>Menu/Back + Select/OK</strong>). When opened while Hold is on, an <strong>Unlock</strong> row sits at the top. Bluetooth, Wi-Fi, FM Radio and Audio Output are always there.</p>
<h2>If you miss the iPod</h2>
<p>Rockbox stays Rockbox. If you want the iPod software, install the RepriseOS or iPod classic package instead; each firmware is its own install.</p>
''' + hold_lock_rockbox() + '''
<h2>When something sticks</h2>
<p>Open the Quick Menu and choose Restart iPod, or hold Power for about 10 seconds to restart the Y2 (then 1.5 seconds to turn it back on). In Iridium’s Settings &gt; Reset, <strong>Set up again</strong> keeps your songs and <strong>Erase microSD Card</strong> wipes the card.</p>
<p>Slow transfers or a computer that does not see the player? <a href="../../troubleshooting/">Troubleshooting</a> lists the fixes, including <a href="../../troubleshooting/usb/">Alternative USB mode</a>.</p>
<p>For every Rockbox button, menu and step-by-step guide, see <a href="../../controls/#rockbox">Rockbox controls</a>, <a href="../../finding-your-way/#rockbox">Rockbox menus</a> and <a href="../../everyday/">everyday tasks with pictures</a>.</p>
</article>''' +
scene('yellow', '<h2 class="left">Once it is&nbsp;running.</h2>' + strip([
  ('rockbox-audio.png', 480, 360, 'A song playing in Rockbox after setup', 'After the questions, Rockbox opens on its own menu. Open Files, pick a folder and press Select/OK.'),
  ('rockbox-files.png', 480, 360, 'The Files browser in Rockbox', 'Your music is in the folders you copied over. Open a folder, choose a track and press Select/OK.'),
  ('guide/rb-theme-new.png', 480, 360, 'Rockbox’s main menu in turquoise and dark blue, with date and volume beside it', 'The same menu in another theme, Themify&nbsp;2 by Dook.')], '../../assets/') + CAPTION_NOTE) +
onward('cyan', '../../everyday/', 'It plays. Now what?', 'Show me how.'), head=route('guide', 'rockbox'))

page('guide/podbox/', 'Getting started with PodBox on the Y2', 'After PodBox is installed: the same card and Wi-Fi questions as Rockbox, then PodBox’s own menus and folders.', 'yellow',
guide_lead('podbox', 'PodBox', 'PodBox is a Rockbox fork by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a>. The first hour is Rockbox’s hour, with PodBox’s own look once it opens.', 'guide/podbox-music.png', 480, 360, 'PodBox’s Music menu with Album, Artist, Genre and Year') +
'''<article class="read">
''' + card_out('PodBox', '../../') + card_in('Iridium’s own extras') + emulator_note() + '''
<h2>Name, card, Wi-Fi</h2>
<p>Press Select/OK for <strong>Set Up</strong>. Enter your name and the player’s name (Play switches character sets, Previous deletes, Next finishes). The card is formatted FAT32 (English setup screens for now). Select is <strong>Choose a Network</strong>; Menu is <strong>Don't connect</strong>. If offered newer software, Select installs and Menu keeps this version.</p>
<h2>PodBox opens</h2>
<p>You land in PodBox, not in Apple’s menus. Open Files, find a folder, play a song. The menus follow PodBox, so a setting you know from stock Rockbox may sit under a different heading.</p>
<h2>Put music on it</h2>
<p>Copy folders onto the iPod drive from your computer, eject, and play from Files. There is no need to build an iTunes library for this firmware.</p>
<p>If the copy feels slow or the computer does not show the player, try <a href="../../troubleshooting/usb/">Alternative USB mode</a>. <a href="../../troubleshooting/">Troubleshooting</a> covers the rest.</p>
<h2>The Y2 extras and the Quick Menu</h2>
<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> On Rockbox builds that can load them, they are preview versions and may change. PodBox 26.12.19 has no Rockbox plugin loader, so it cannot load Rockbox plugins or our .rock add-ons at all.</p>
<p><strong>The Quick Menu is always there.</strong> Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) on any firmware for Bluetooth, Wi-Fi, FM Radio and Audio Output. Press Menu/Back to close it.</p>
''' + hold_lock_rockbox() + '''
<h2>When something sticks</h2>
<p>Open the Quick Menu and choose Restart iPod, or hold Power for about 10 seconds (then 1.5 seconds to start again). Iridium’s Settings &gt; Reset offers <strong>Set up again</strong> (keeps songs) and <strong>Erase microSD Card</strong>.</p>
<p>PodBox shares its Rockbox button layout and menus: see <a href="../../controls/#rockbox">Rockbox controls</a>, <a href="../../finding-your-way/#rockbox">Rockbox menus</a> and <a href="../../everyday/">everyday tasks with pictures</a>.</p>
</article>''' +
onward('orange', '../../everyday/', 'It plays. Now what?', 'Show me how.'), head=route('guide', 'podbox'))

page('guide/rockpod/', 'Getting started with RockPod on the Y2', 'After RockPod is installed: FAT32 card, files on the drive, and RockPod’s own menus.', 'cyan',
guide_lead('rockpod', 'RockPod', 'RockPod is a Rockbox fork by <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a>. Set the card up, copy your folders, and learn its menus with the wheel.', 'rockbox-audio.png', 480, 360, 'A song playing in Rockbox, which RockPod is built on') +
'''<article class="read">
''' + card_out('RockPod', '../../') + card_in('RockPod’s add-ons and Iridium’s own extras') + emulator_note() + '''
<h2>Name, card, Wi-Fi</h2>
<p>Press Select/OK for <strong>Set Up</strong>. Enter your name and the player’s name (Play switches character sets, Previous deletes, Next finishes). The card is formatted FAT32 (English setup screens for now). Select is <strong>Choose a Network</strong>; Menu is <strong>Don't connect</strong>. If offered newer software, Select installs and Menu keeps this version.</p>
<h2>RockPod opens</h2>
<p>RockPod greets you with its own menus. Files is still the honest way in: open a folder, press Select/OK, listen. Themes and plugins follow RockPod, not Apple’s Settings list.</p>
<h2>Put music on it</h2>
<p>Copy folders onto the iPod drive, eject, and play them from Files. Keep the folders named the way you like them. RockPod does not need an iTunes library to start.</p>
<p>If the copy feels slow or the computer does not show the player, try <a href="../../troubleshooting/usb/">Alternative USB mode</a>. <a href="../../troubleshooting/">Troubleshooting</a> covers the rest.</p>
<h2>The Y2 extras and the Quick Menu</h2>
<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> They may still change, and not every build carries them yet. When they are present, look under Plugins, then Applications. YouTube Music stands there as well.</p>
<p><strong>The Quick Menu always works.</strong> Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) on any firmware for Bluetooth, Wi-Fi, FM Radio and Audio Output. Press Menu/Back to close it.</p>
''' + hold_lock_rockbox() + '''
<h2>When something sticks</h2>
<p>Open the Quick Menu and choose Restart iPod, or hold Power for about 10 seconds (then 1.5 seconds to start again). Iridium’s Settings &gt; Reset offers <strong>Set up again</strong> (keeps songs) and <strong>Erase microSD Card</strong>.</p>
<p>RockPod shares its Rockbox button layout and menus: see <a href="../../controls/#rockbox">Rockbox controls</a>, <a href="../../finding-your-way/#rockbox">Rockbox menus</a> and <a href="../../everyday/">everyday tasks with pictures</a>.</p>
</article>''' +
onward('orange', '../../everyday/', 'It plays. Now what?', 'Show me how.'), head=route('guide', 'rockpod'))

page('sync/', 'Put your music on it: Finder, iTunes, Apple Devices, Rhythmbox', 'How to fill the player from a Mac, a Windows PC or Linux, and why your computer thinks it is an iPod.', 'cyan',
lead('Plug it&nbsp;in.', 'Your computer says hello to an iPod. The iPod says hello back. Nobody mentions the elephant in the room.', y2('y2-connected.png', 480, 360, 'The Y2’s own screen after a sync with a Mac: OK to Disconnect'),
     go=pick('repriseos', lambda s: '?firmware=%s#%s' % (s, 'rockbox' if s in ('rockbox', 'podbox', 'rockpod') else 'ipod'))) +
'''<section class="poster" id="ipod" data-for="ipod" data-poster="night"><div class="in"><h2>Which computer is on your&nbsp;desk?</h2>
<ul class="hosts pick"><li><a href="#mac">A Mac</a></li><li><a href="#windows">Windows</a></li><li><a href="#linux">Linux</a></li></ul></div></section>
<article class="read" data-for="ipod">
''' + usb_slow('../') + '''
<h2 id="mac">On a Mac</h2>
<p>Since 2019 there’s no iTunes on a Mac. Its work was split in two: the Music app keeps your songs, and Finder puts them on the iPod.</p>
<ol class="steps"><li>Put your songs or your ripped CDs into the <strong>Music</strong> app, as always.</li><li>Plug in the player. Open a <strong>Finder</strong> window. Your iPod is in the list on the left, by the name you gave it.</li><li>Click it, open the <strong>Music</strong> tab, tick <strong>Sync music</strong>, and choose everything or just a few albums.</li><li>Press <strong>Apply</strong>. When it’s done, click the small eject sign next to the name. Then unplug.</li></ol>
<p>On an older Mac, iTunes does both jobs and the steps below are yours.</p>
<h2 id="windows">On Windows</h2>
<p>There are two ways in, depending on what you use.</p>
<ol class="steps"><li><strong>iTunes</strong>: plug in, click the little iPod picture near the top, choose Music, tick Sync Music, press Apply.</li><li><strong>Apple Music with Apple Devices</strong>: songs live in Apple Music, and Apple Devices does the copying. Open it, choose your iPod on the left, then Music.</li><li>Before you unplug, eject. In both programs it’s a button beside the iPod’s name.</li></ol>
<p>Songs you only rent from Apple Music’s subscription never worked on an iPod classic, and they don’t work here. Songs you bought or ripped do.</p>
<h2 id="linux">On Linux</h2>
<ol class="steps"><li>Plug in and open <strong>Rhythmbox</strong>. The iPod is in the list on the left.</li><li>Drag songs onto it.</li><li>Right-click it, choose Eject.</li></ol>
<p>Rather not use a music program at all? Open the player like a memory stick and drop files into its <strong>Music</strong> folder. The next time the iPod starts, they’re in the library.</p>
</article>''' +
scene('yellow', '<h2 class="left">Two USB&nbsp;modes.</h2><div class="right big"><p>Normally the iPod’s own software answers the computer directly, just like the real thing. That is <strong>Default</strong> mode.</p><p><strong>Transfers feel slow in Default?</strong> Switch to <strong>Alternative</strong> in the Quick Menu, under USB. Linux answers with the same drive and serial number. In Alternative mode the iPod asks <strong>Charge</strong> or <strong>Sync</strong> when the cable connects; on Rockbox open <strong>Plugins &gt; Applications &gt; USB Connect</strong> first.</p><p><a href="../troubleshooting/usb/">How Alternative USB mode works, and what to expect</a>.</p>' + ('' if works('Alternative USB mode') else '<p>Alternative USB mode has a <a href="../progress/#limits">known problem</a> today. If it does not work for you, switch back to Default.</p>') + '</div>', 'ipod') +
'''<article class="read" id="rockbox" data-for="rockbox">
<h2>Rockbox, PodBox and RockPod</h2>''' + rockbox_music('../') + usb_slow('../') + '''
</article>
<article class="read">
<h2>The card format</h2>
<p>Card setup, resets and erases make a FAT32 (Windows format) card. It works with Windows, Linux and Macs, and it is the only kind Rockbox can read. HFS+ is an experimental option for developers only, under Iridium’s Settings, Developer.</p>
<p>To change an old Mac card, open Iridium’s Settings, Reset, Set up again. It erases the iPod’s part of the card, so fill it again afterwards.</p>
<h2>The one rule</h2>
<p>Eject before you unplug. An iPod writes its list of songs last, and if you pull the cable a moment too soon, that list is the thing that’s missing. The songs are there. The iPod just doesn’t know it.</p>
<p>Did it anyway? We all do. Plug it back in, choose <strong>Connect now</strong> in the Quick Menu, and eject properly this time.</p>
<h2>Before you plug it in</h2>
<p><a href="../progress/#limits">Known problems today</a> is a short list. Read it first, above all with Rockbox, PodBox or RockPod on the player.</p>
<p>Slow transfers in Default mode? <a href="../troubleshooting/usb/">Switch to Alternative USB mode</a>. More help is in <a href="../troubleshooting/">Troubleshooting</a>.</p>
</article>''' +
onward('night', 'how-it-was-built/', 'All of this took a while.', 'How it was made.'), head=route('parts', 'repriseos'))

page('how-it-was-built/', 'How the iPod Classic emulator vPod was made', 'How vPod, the iPod Classic emulator, and Iridium, the Linux distribution forked from Y2Linux, were built: ARM guest execution, S5L8702 models and guest firmware.', 'night',
lead('How it was&nbsp;made.', 'vPod is an iPod Classic emulator. Iridium is the Linux distribution, forked from Y2Linux, that it runs on. This is the engineering story: what executes where, how the iPod classic hardware is modeled, and what the failures taught us.', img('iridium-dark-bolt.png', 480, 360, 'Iridium’s first menu while charging', lazy=False)) +
'''<article class="read">
<p class="small">This page is the technical companion to the story on the <a href="../">home page</a>. The short version is for everybody; this one is for developers who want to know where the guest code runs, which registers are real, and why the layer is shaped this way. <a href="../developers/">The developer page</a> has the build commands and extension guide.</p>
<h2>The machine in one page</h2>
<p>An Innioasis Y2 is a small Linux handheld: a MediaTek MT6582 (four Cortex-A7 cores, 32-bit ARMv7), about 1 GB of RAM, a 480 by 360 panel, Wi-Fi, Bluetooth, an FM tuner, a microSD slot and a USB port. Iridium is the Linux distribution that runs on it. It is a fork of <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a>, with the Iridium menu and selector, first-time setup, the card split, wireless controls, updates, YouTube Music and the desktop added on top.</p>
<p>vPod is the iPod Classic emulator inside Iridium. It presents the hardware of an iPod classic (S5L8702, the 6G/7G chip) to guest firmware: Apple’s iPod classic 2.0.5, RepriseOS, Rockbox 6G, PodBox and RockPod. The guest supplies its own kernel, drivers, menus and audio code; vPod supplies the machine underneath. The Apple-based Classic images carry only the small 10-word storage patch described below; the Rockbox family runs its own builds, and the device model never checks which firmware is running.</p>
<p>The word emulator needs one qualification. vPod emulates the iPod classic’s hardware, but it does not emulate the ARM CPU cycle by cycle. The guest is ARMv5 code for an ARM926EJ-S. The Y2’s Cortex-A7 runs AArch32, so the same ARM instructions execute directly on the real processor. vPod only traps what a normal Linux process is not allowed to do: access unmapped device registers, run privileged ARM instructions, or touch memory outside its mapped view. That is why the project sometimes calls the layer a runtime or a paravirtual layer rather than a classic interpreter-based emulator.</p>
<h2>Iridium underneath: one owner at a time</h2>
<p>Iridium is a fork of <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a>, not a separate OS. Y2Linux supplies the kernel, Buildroot userland and init scripts; Iridium adds the boot hooks, selector, storage split, wireless services, desktop, update channel and first-boot data seed on top. That boundary matters when debugging: a problem in <code>/data/podium</code> is usually Iridium, while a kernel or driver problem usually belongs upstream.</p>
<p><strong>The selector owns the handoff.</strong> <code>podium-conduit</code> starts last at boot, after Linux’s own services, and runs one experience at a time: an iPod family guest through <code>podium-emulator</code> and <code>runner-y2</code>, Reborn, or the LXDE-style desktop. It writes the choice to <code>/data/podium/mode</code> and the USB identity to <code>/data/podium/usb-identity</code>, and checks that the vPod drive is free before exporting it. The panel, buttons, audio device and USB port each have one owner; switching experiences stops the old owner first.</p>
<p><strong>One library, two card partitions.</strong> The microSD card is split between a FAT32 Y2Linux shared area (label <code>Y2</code>, mounted at <code>/media/sd</code>) and the whole-disk vPod drive (type <code>0xda</code>, described above). <code>S02iridium-split</code> runs before anything mounts the card. <code>iridium-split</code> and <code>iridium-fatmove</code> can move the boundary from 10% to 90% in 5% steps by rewriting FAT cluster numbers and copying only the used clusters that would fall outside the new volume, with journaled undo data in <code>/data/podium/split</code>. <code>podium-library</code> writes <code>iTunesDB</code> and a track manifest for the guest disk; <code>vdisk.c</code> builds the guest FAT32 in memory from that manifest, and <code>iridium-vpod</code> loop-mounts the same volume for Linux tools at the offset stored in the drive’s partition table. Only one writer is allowed at a time.</p>
<p><strong>Services stay on the host.</strong> Wi-Fi, Bluetooth, FM radio and audio routing are Linux services behind <code>podium-radio</code>, <code>podium-radio-ctl</code>, <code>podium-wireless</code> and <code>podium-btvol</code>. Guest extensions reach them through the hypercalls below, and the Iridium menu uses the same tools, so a radio fix does not need a guest firmware rebuild. The desktop is an Alpine Linux armv7 (musl) root with its own Xorg, Openbox, PCManFM, LXTerminal and Rhythmbox with libgpod. <code>iridium-desktop</code> bind-mounts <code>/proc</code>, <code>/sys</code>, <code>/dev</code>, the card and the vPod drive, starts Xorg and x11vnc, and tears the session down on exit; <code>iridium-pointer</code> turns the wheel and buttons into a mouse and keyboard through uinput.</p>
<p><strong>Updates and self-repair.</strong> Iridium updates through Y2Linux’s signed channel, republished with Iridium’s system and recovery images, its own release key and a revision suffix (<code>1.0.0-beta.9.3.53-iridium.1</code>), so Update Now keeps Iridium and never writes <code>/data</code>. Because an upstream image or service can overwrite root files, <code>iridium-repair snapshot</code> mirrors Iridium’s userspace overlay to <code>/data/iridium</code> and the boot hook checks its SHA-256 sums, restoring only Iridium’s files. A user-space apk split by package churn (<code>iridium-runner</code>, <code>iridium-core</code>, <code>iridium-media</code>, keys and so on) is designed in <a href="''' + DOC + '''plan/20-iridium-apk-packages.md">docs/plan/20-iridium-apk-packages.md</a>; it is a plan, not a shipped updater yet.</p>
<h2>Where the guest code runs</h2>
<p>The host side is two programs. <code>runner-y2</code> owns the guest’s memory, CPU state and device models. <code>podium-emulator</code> is the front end: it owns the panel, the keys, the frame stream and the guest life cycle. The selector, <code>podium-conduit</code>, decides which experience runs and keeps one owner for the screen, audio, disk and USB port.</p>
<ul>
<li><strong>Memory.</strong> Guest DRAM is mapped at the addresses the firmware expects (<code>0x08000000</code> and its aliases), so guest pointers need no translation. Other windows cover IRAM, the NOR identity area and the S5L8702 peripheral range.</li>
<li><strong>Device accesses.</strong> Device register pages are left unmapped. A load or store there raises a fault. The runner’s signal handler decodes the instruction and address, asks the matching C model what the chip would return, updates the model state, and resumes the guest.</li>
<li><strong>Privileged instructions and vectors.</strong> MRS, MSR, CP15 and exception returns are replaced by trap words when a page is first executed. A small just-in-time translator handles the code right after a trap and the guest exception vectors, which live at addresses Linux will not map. Ordinary guest code runs natively.</li>
<li><strong>Hot stubs.</strong> Two guest functions that mask and unmask interrupts run thousands of times a second. The loader rewrites them to native stubs in <code>pv.c</code> that update a shadow copy of the interrupt state, so the common case avoids a trap without changing what the guest sees.</li>
</ul>
<p>Each full trap costs about 4.2 microseconds on the player once Linux is configured correctly. That number is the core performance budget of the whole layer. The first working build used the stock kernel command line, which includes <code>user_debug=31</code>: Linux wrote a full register dump to the kernel log on every fault. A trap took about 155 microseconds, nearly forty times longer, and music played at roughly a seventh of real time. Disabling that logging with the <code>y2_udebug.ko</code> module, loaded at boot by <code>S85user-debug</code>, is the single change that made real-time audio possible. Optimising inside the runtime could not have recovered that gap.</p>
<h2>What vPod models</h2>
<p>The machine model lives in <code>firmware/runner/s5l8702.c</code> and the device files beside it. The rule is to model the chip, never the guest: nothing checks whether the firmware is Apple’s, RepriseOS or Rockbox. Both kinds of firmware see the same hardware contract.</p>
<div class="scroll spec"><table><thead><tr><th>Guest sees</th><th>Model and source</th></tr></thead><tbody>
<tr><th>Interrupts, timers, DMA, LCD, I2S, ATA, PMU, click wheel, audio mailbox</th><td><code>s5l8702.c</code> and the <code>dev_*.c</code> models decode register windows and keep guest time at real time with deadlines.</td></tr>
<tr><th>Display</th><td>The guest’s 320 by 240 RGB565 frames are composed by the modeled layer compositor, sent over a pipe to <code>podium-emulator.c</code>, and scaled 1.5 times to the Y2’s 480 by 360 panel. The default CPU bilinear scaler costs about 12.6 ms per frame and 21.6 ms of latency on the player. A GPU path through Lima and EGL was built and measured slower (14.5 ms and 23.4 ms), so it is optional.</td></tr>
<tr><th>Disk</th><td>The second microSD partition is a whole iPod disk (type <code>0xda</code>): a partition table, a firmware partition at sector 63 and a FAT32 or HFS+ volume 16 MB in. <code>vdisk.c</code> maps sectors through <code>disk_extent</code>; firmware sectors are answered from internal MMC so card clusters cannot overwrite the firmware bytes. The guest sees 4096-byte logical blocks, and ATA IDENTIFY reports a non-rotating device so firmware can skip platter spin-up waits.</td></tr>
<tr><th>Audio</th><td>The SM1 DSP program is not executed. When the guest posts MP3 or AAC frames to the DSP mailbox, the host decodes them natively with minimp3 or FAAD and writes PCM into the slot ring the guest reads. The I2S DMA FIFO is drained to Linux audio. Volume maps to the guest’s own steps and the ALSA master is left at unity.</td></tr>
<tr><th>Battery and charger</th><td>The PCF50635 PMU model answers the guest’s ADC, MBCS1/2/3 and GPIO reads from the live host battery file (<code>/run/y2/power.json</code> or <code>PODIUM_POWER_JSON</code>). Host percent is mapped to the ADC thresholds of the guest’s own gauge, not to a forced icon. The stock Apple status bar forces a full green cell with a bolt while charging and a full cell with a plug when charged; Rockbox draws its own gauge and plug from the same PMU and GPIO signals. Both are correct because each firmware reads the signals its own way. vPod does not patch the guest’s status-bar code to override that.</td></tr>
<tr><th>Input</th><td>The click wheel controller at <code>0x3C200000</code> and the hold switch are modeled; the front end forwards the real Y2 wheel and button events from Linux input.</td></tr>
<tr><th>USB</th><td>The guest’s DesignWare DWC2 OTG controller is backed by Linux’s raw-gadget device. In Default mode the guest’s own USB stack enumerates and speaks mass storage, so a computer sees an iPod because the iPod code is answering. In Alternative mode Linux presents the same disk and serial number. Only one owner has the port at a time.</td></tr>
</tbody></table></div>
<h2>How the guest firmwares differ</h2>
<p>Apple’s iPod classic 2.0.5 and RepriseOS share the same RTXC kernel, the Silver UI framework, the SQLite iTunes database and the same hardware probes. They expect orderly sleep and shutdown because that is when preferences and library state are flushed; killing the guest like a lamp loses that state. RepriseOS adds its extension system and an SDK, which is what makes the Linux bridge possible without changing its core.</p>
<p>Rockbox 6G, PodBox and RockPod are different firmware on the same chip. They bring their own drivers, filesystem code and user interface. Rockbox reads the charger pin from PMU GPIO group 11, uses its own voltage tables for battery percentage, and cannot read an HFS+ volume, so on a Mac-format card vPod exposes a generated FAT view of the same music and keeps Rockbox’s writes in a small overlay. None of these differences appears in the runner as a firmware check; they are all consequences of the same modeled hardware and the storage the host provides.</p>
<p>The host bridge is the one deliberate guest-visible extension. A RepriseOS extension issues ARM <code>UDF 0xe7f600f5</code>; the runner traps it and routes <code>r0</code> to the front end or host tools. Operation <code>0x100</code> opens an Iridium page over the paused guest, <code>0x101</code> makes a synchronous data call, and <code>0x102</code> asks Iridium to stage an install and restart the guest. Wi-Fi, Bluetooth, YouTube Music and installs use this path. The guest extension is an ordinary relocatable <code>.rvx</code>, and the host owns the network, downloads and the volume when the guest is not running. One writer at a time protects the library.</p>
<h2>What went wrong, and what it taught us</h2>
<h3>Starting the machine</h3>
<p>The first two weeks were spent turning a blank screen into a booting OS. The firmware walks through memory, clocks, the PMU, the disk and the display in a fixed order. Every read had to match what the real chip would have returned, or the boot stopped with no message. The bring-up record is the list of those answers. The machine reached the main menu on 10 December. The hardware map and the compatibility documents still check each claim against the shipped code or a live trace.</p>
<h3>The song under the noise</h3>
<p>When music first played, it dissolved into hiss with the tune still faintly underneath. The card had been laid out as a whole filesystem instead of an iPod disk, so the filesystem’s cluster chains resolved through the range reserved for the firmware partition. vPod now serves the firmware range from internal MMC, and the drive tools refuse a volume whose sector 0 is a filesystem instead of a partition table. The same rule keeps every later format and resize safe.</p>
<h3>The cable and the cache</h3>
<p>For USB sync, the project chose to let the guest’s own stack do the talking and pass bytes through raw-gadget, rather than have Linux impersonate an iPod. That preserved the real identity, but exposed bugs in the guest’s USB mass-storage path. The Apple-based Classic guests (Retail OS 2.0.5 and RepriseOS) carry a small 10-word cache patch: READ(10) and WRITE(10) take the direct path, and SYNCHRONIZE CACHE flushes the slot cache before the disk sync callback. Those are storage correctness fixes, not UI or battery overrides. On 21 December the Y2 appeared in Finder as an iPod; the next day it synced music, ejected cleanly and played it.</p>
<h3>Sleep, settings and mono audio</h3>
<p>RepriseOS asked for a language every morning because the guest was being cut off instead of put to sleep. An iPod writes settings when it sleeps; the runtime now follows that lifecycle and writes back state. The mono-song crash came from the DSP slot geometry: the host answered every frame as if it were stereo, so a mono stream advanced the guest’s ring pointer by twice its real length. Fixing the frame stride fixed every mono recording.</p>
<h3>Battery and charging status</h3>
<p>Battery status was a signal problem, not an icon problem. The cable predicate lives in PMU MBCS1 bit 2; the charger pin is GPIO group 11 bit 4; charging, full and external-resting states also show in MBCS2 and MBCS3. Once those signals match a real iPod, the stock Apple UI draws its full-cell charging bolt and charged plug by itself. The open Rockbox guest keeps its own gauge and plug. The project removed an experimental status-bar patch after checking the stock image: the stock Classic forces a full cell on a charger and does not show a live percentage in the status bar. The host feeds the signals; the firmware owns the drawing.</p>
<h2>Building and testing it</h2>
<p>Most of the work happens on a bench that boots the same runner and guest images inside a Colima VM on a Mac. That lets us crash, rewind and repeat a boot in seconds. The Y2, when reachable, is the final judge: the same package, the real panel, the real card and the real USB port. A result is marked on the player, on the bench or not yet for that reason. A bench pass is useful evidence, not proof about the hardware.</p>
<pre><code>tools/test-all                 host tests, ARM builds, read-only live checks
tools/hwmap check              register map against its sources
tools/test-classic-ui          boot a guest, send keys, capture frames
tools/e2e-guest.sh             boot, keys, frames and power on the bench
firmware/build-package.py      build a flashable package for the Y2
tools/site-check               links, images, credits and copy checks for this site</code></pre>
<p>The project does not flash a player without the owner’s word, and release notes say what was built, what was tested and what was not. The same rule applies to this site: every screenshot is a frame from the running software, not a drawing.</p>
<h2>Read the code and notes</h2>
<ul>
<li><a href="''' + DOC + '''HOW-IT-WORKS.md">How Iridium works</a>, the mechanism guide</li>
<li><a href="''' + DOC + '''COMPATIBILITY-LAYER.md">Compatibility layer</a>, what the layer promises a guest</li>
<li><a href="''' + DOC + '''CLASSIC-6G.md">Classic 6G hardware contract</a> and the <a href="''' + DOC + '''HARDWARE-MAP.md">hardware map</a></li>
<li><a href="''' + DOC + '''IRIDIUM-REPRISE-BRIDGE.md">Iridium and RepriseOS bridge</a>, the hypercall contract</li>
<li><a href="''' + DOC + '''STORAGE.md">Storage</a>, <a href="''' + DOC + '''UPDATES.md">Updates</a> and <a href="''' + DOC + '''DESKTOP.md">the desktop</a></li>
<li><a href="''' + DOC + '''USB-BRIDGE.md">USB bridge</a> and <a href="''' + DOC + '''USB-SYNC.md">USB sync</a></li>
<li><a href="''' + DOC + '''FEATURES-AND-PROGRESS.md">Features and progress</a> and <a href="''' + DOC + '''TESTING.md">Testing</a></li>
<li><a href="''' + DOC + '''MVP-RETROSPECTIVE.md">Preview Release MVP retrospective</a></li>
</ul>
</article>''' +
scene('lime', '<h2 class="left">Made by one person and a&nbsp;crowd.</h2><p class="big right"><a href="https://ko-fi.com/teamslide">Ryan Specter</a> makes Iridium and vPod with AI coding tools (agentic development tools): Claude, Antigravity, Freebuff and Grok Build. A real player on the desk keeps everybody honest. The knowledge underneath belongs to people who’ve studied iPods for twenty years. <a href="../credits/">Meet them.</a></p>') +
onward('pink', 'credits/', 'None of this started with us.', 'Nobody builds this alone.'))

ROWS = progress.load()
page('progress/', 'What works so far on the Innioasis Y2', 'The progress tracker of Iridium and vPod: what works on a real Innioasis Y2, what works in part, what goes wrong today, and what nobody has tried on a player yet.', 'lime',
lead('What works so&nbsp;far.', 'One line for every feature: does it work on a real Y2, how do we know, and what is still missing?', img('wheel/main-6.png', 480, 360, 'The iPod’s Settings row with its free space', lazy=False)) +
'''<article class="read progress">
<h2>This is a&nbsp;preview.</h2>
<p>You can use it, and it gets better every week. Some things still go wrong. This page says which, so that nothing takes you by surprise. The newest line is from ''' + progress.day(max(r['date'] for r in ROWS)) + '''.</p>
''' + progress.meaning() + '''
<p>What people do with a real player counts most: what we use on our own Y2, and what other owners tell us. Then come our camera, our microphone and the computer at the other end of the cable. If two reports disagree, the newer one is on this page.</p>
<p>The test bench is a computer that behaves like the Y2 and runs the same software. We can crash it as often as we like. It finds mistakes. It never makes a feature “works on the Y2”.</p>
<h2 id="limits">Known problems today</h2>
<p>Good to know before you install. What we solve leaves this list.</p>
''' + progress.limits(ROWS) + '''
<p>Did something else go wrong? Tell us. Write which firmware and version you have, what you pressed and what happened. A photo of the screen helps.</p>
<p><a class="go" href="''' + DISCORD_HREF + '''">Talk to us on Discord</a> <a class="go" href="''' + NEW_ISSUE + '''">Open an issue</a></p>
<h2 id="features">Every feature</h2>
''' + progress.switch(ROWS) + progress.tables(ROWS) + '''
<h2 id="to-map">Still to be mapped&nbsp;out</h2>
<p>The iPod does these jobs with chips of its own. Before a Y2 can stand in for one of them, somebody has to work out how the iPod talks to it. What we know so far is in the <a href="''' + DOC + '''HARDWARE-MAP.md">hardware map</a>.</p>
''' + progress.unmapped(ROWS) + '''
<h2 id="change-a-line">Change a&nbsp;line</h2>
<p>You tried something on your Y2 and it went better, or worse? <a href="''' + NEW_ISSUE + '''">Tell us in an issue</a>: what you did, with which firmware and version, and how it went. That is proof, and it changes the line.</p>
<p>The page is made from one file, <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/tools/site/progress.tsv">progress.tsv</a>, with one row per feature. You can change the row yourself and build the page again. A row without proof is refused.</p>
<pre><code>python3 tools/site/progress.py
python3 tools/site/gen.py</code></pre>
<p>The tests and measurements are in <a href="''' + DOC + '''FEATURES-AND-PROGRESS.md">Features and progress</a>. What was asked for, and how far it got, is in the <a href="''' + DOC + '''MVP-RETROSPECTIVE.md">retrospective</a>.</p>
</article>''' +
onward('pink', 'credits/', 'It took more than four weeks, really.', 'Nobody builds this alone.'))

page('developers/', 'For developers: inside the vPod iPod Classic emulator and Iridium', 'Inside the vPod iPod Classic emulator and Iridium, the Linux distribution forked from Y2Linux: native ARM execution, device models, bridge and tests.', 'cyan',
lead('Take the back&nbsp;off.', 'vPod is an iPod Classic emulator. Iridium is the Linux distribution, forked from Y2Linux, that runs it. The story ends here and the engineering begins: addresses, traps and file names from now on.', img('extras-item.png', 480, 360, 'An item page drawn by our extension', lazy=False)) +
'''<article class="read">
<h2>The short version</h2>
<p>vPod runs iPod firmware for the S5L8702 (iPod classic) natively on the MT6582 of the Innioasis Y2. Guest code executes in place on a Cortex-A7. The runner supplies the MMU view, the privileged state and the devices. Iridium is the Linux side: selector, storage, radio, power, packages.</p>
<p>The longer engineering story, including the first bring-up, the trap cost and the guest firmware differences, is in <a href="../how-it-was-built/">How it was made</a>.</p>
<p>What works on a player, and what doesn’t yet, is in <a href="../progress/">What works so far</a>. It is made from <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/tools/site/progress.tsv">one file with one row per feature</a>. Found something out? Change the row and add your proof.</p>
<h2 id="paths">Three ways to build for the Y2</h2>
<p>You can make custom firmware for the Innioasis Y2 from three starting points. This page covers the third; the Innioasis Updater developer guide covers the first and links the same publishing process.</p>
<ol>
<li><strong>Use an Android base firmware.</strong> Start from a clean Android base ROM whose radios are enabled. The downloads, release asset names and Updater CE manifest steps are on <a href="https://innioasis.app/developers.html">Innioasis Updater for developers</a>.</li>
<li><strong>Use a Linux base.</strong> Fork <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a> when you want your own Linux distribution on the Y2. Iridium is built on Y2Linux and adds the selector, the Linux desktop, onboarding, the radio and power services, and vPod; fork Iridium if you want that base.</li>
<li><strong>Build for iPod classic and run it in Iridium + vPod.</strong> Keep your iPod Classic firmware (RepriseOS, RevisionOS, Rockbox or a Rockbox fork, or a Classic 2.0.5 build) and package it for the Y2 with Iridium and vPod. vPod supplies the iPod Classic hardware and Iridium supplies the Linux side, Wi-Fi, Bluetooth, USB and onboarding. Use the <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/DEVELOPERS.md">developer guide</a> and the <a href="#skills">agent skills</a> below.</li>
</ol>
<h2>How a guest runs</h2>
<ul>
<li><strong>Memory.</strong> Guest DRAM is mapped at the guest’s own addresses (0x08000000 and its aliases), so pointers need no translation.</li>
<li><strong>Privileged instructions.</strong> MRS, MSR, CP15 and exception returns are replaced by trap words when a page is first executed. Each lands in the runner’s signal handler and costs about 4.2 µs.</li>
<li><strong>Devices.</strong> The register windows stay unmapped. A fault is decoded and answered by a model in <code>s5l8702.c</code>: interrupt controllers, timers, DMA, LCD, ATA, I2S, the PMU, the click wheel and the audio DSP’s mailbox.</li>
<li><strong>Audio.</strong> The DSP program isn’t run. A posted frame is decoded natively (minimp3, FAAD) into the slot ring that the OS reads.</li>
<li><strong>Films.</strong> The helper <code>podium-video</code> decodes H.264 on the Linux side, and the runner keeps the picture in step with the iPod’s own sound while the iPod’s own film chip is still being mapped. Rockbox’s MPEG player is plain ARM code and runs smoothly on the Y2. RepriseOS still stutters there, and jumping inside a film isn’t confirmed on a player in any firmware; <a href="../progress/">What works so far</a> has the rows. Logs: <a href="''' + DOC + '''evidence/2026-12-24-video-swarm/repriseos-y2/README.md">Notes from the Y2</a> and <a href="''' + DOC + '''evidence/2026-12-24-video-swarm/rockbox-video/README.md">from the bench</a>.</li>
<li><strong>USB.</strong> In Default mode the guest’s own device stack drives the port through raw-gadget. In Alternative mode Linux presents the same disk and serial number.</li>
<li><strong>FM radio (working in part).</strong> Presents an emulated iPod Radio Remote (RF Tuner lingo <code>0x07</code>) over serial iAP in <strong>On</strong> mode so RepriseOS displays its native Radio row, pane and screen (<code>y2-radio.rvx</code> 0.4.0); <strong>Alt</strong> mode launches Iridium’s Classic Radio player (<code>podium-radio --fm</code>). <strong>Online Station Info</strong> adds Open-Meteo geocoding and RDS lookup. Unplugging stops the tuner and FM audio (<code>acc_jack_guard</code> and <code>dock_jack_guard</code>). Simulated unplug is verified live; physical unplug and listening checks are still open. <a href="''' + DOC + '''FM-RADIO.md">Details</a>.</li>
<li><strong>Microphone (in progress, not supported yet).</strong> The Classic asks a headset chip on I2C (address 0x72) whether a microphone is there before Voice Memos will record. That chip and the capture path from the Y2’s own microphone are both unfinished.</li>
<li><strong>Neutrality.</strong> The runner branches on hardware state and never on a firmware’s name. A fix counts when RepriseOS and Rockbox have both passed on the player.</li>
</ul>
<h2>RepriseOS talks to Linux</h2>
<p>An extension reaches Linux with one undefined instruction, <code>0xe7f600f5</code>. <code>r0</code> holds the operation, <code>r1</code> the argument. RepriseOS and its SDK are unchanged, and on a real iPod the extension sees no answer and says so.</p>
<pre><code>0x100  open one of Iridium's pages over the iPod
0x101  data call: { op, request, length, reply, size, ticket }
0x102  apply staged installs, then restart the iPod

ticket   0 answered   -1 no tool   -2 failed   -3 timed out
request  up to 1,023 bytes    reply  up to 8 KB, tab-separated lines

op 1-18, 38   podium-radio-ctl      Wi-Fi, Bluetooth, audio output
op 19-27      iridium-youtube-ctl   sign-in, search, playlists
op 29-33      jobs                  start, look, stop, collect, restart
op 34-37      iridium-install       list, info, stage, remove
op 40         iridium-install       update every installed extension and Rockbox add-on</code></pre>
<p>A long task is a job. Op 30 returns its percentage, bytes, speed and seconds left, so the extension can draw progress while the iPod keeps running. The contract is in <a href="''' + DOC + '''IRIDIUM-REPRISE-BRIDGE.md">the bridge document</a>.</p>
<h3>Who may write to the disk</h3>
<p>While RepriseOS runs, only RepriseOS writes to its volume. Linux keeps finished downloads outside it, hands them over in pieces (op 32), and Folder Sync files them. When RepriseOS isn’t running, Linux may write. Breaking this rule is how libraries get lost.</p>
<h2>Write an extension</h2>
<ol class="steps"><li>Get the RepriseOS SDK and build one of its samples. An extension is a relocatable <code>.rvx</code> with a manifest.</li><li>Look at <code>firmware/rvx/</code>. The shared pieces are <code>radio.c</code> (the data call), <code>working.c</code> (the waiting page), <code>online.c</code> (asks for Wi-Fi first when there’s no network) and <code>keyboard.c</code> (the letters along the bottom).</li><li>Test for Linux before you offer anything that needs it.</li><li>Try it in the bench runner, then on a player.</li></ol>
<p>RepriseOS’s own <strong>USB Debug</strong> extension works here too. It gives you frames and key presses over the cable without any help from Linux.</p>
<h3>Where extensions, apps and games come from</h3>
<p>Official RepriseOS extensions come from <code>https://raw.githubusercontent.com/RepriseOS/extensions/catalog/catalog-v2.json</code>, the same catalog branch and file that the RepriseOS Installer desktop app reads. Homebrew apps and games come from <code>https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json</code>, also the same catalog the desktop app reads. The device tools <code>iridium-install</code> and <code>iridium-extension-catalog</code> read those addresses and check every package by SHA-256.</p>
<p>The official extensions bundled in <code>firmware/guest/classic-2.0.5/extensions</code> are the stable packages from that RepriseOS catalog. Our own extensions (<code>wifi</code>, <code>bluetooth</code>, <code>voice-memos</code>, <code>youtube-music</code>, <code>credits</code>, <code>power-off</code>, <code>reprise-update</code>, <code>extension-manager</code>, <code>ext-diag</code>, <code>better-keyboard</code>, <code>y2-radio</code> and <code>usb-sync-charge</code>) are built from this repository and are not in the RepriseOS catalog.</p>
<p>Click-wheel games download as zips from <code>games/clickwheel-games</code> in <code>ryan-specter/y2linux-vpod</code>, with <code>y1-community/y2linux-vpod</code> as the fallback. The catalog of those zips is <code>firmware/poc/games/catalog-clickwheel.tsv</code>, generated by <code>tools/games-catalog</code>.</p>
<h3>Our own package repository and Linux payloads</h3>
<p>Our own extensions are packaged in <code>repriseOS-extensions/packages/</code> in this repository: <code>catalog-v1.json</code> (RepriseOS schema version 2, firmware id <code>660eb6ff</code>), the twelve <code>.rvx</code> files, <code>linux/youtube-music.tar.gz</code>, and <code>rockbox/catalog-v1.tsv</code> with nine <code>.rock</code> add-ons. The primary URL is <code>https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages/catalog-v1.json</code>; the <code>y1-community/y2linux-vpod</code> mirror has the same path. The device merges this catalog over the official RepriseOS catalog, so an own id wins, and every first-install zip embeds the whole folder at <code>/data/podium/own-extensions/</code> for offline first installs. The last live copy is cached at <code>/data/iridium/own-catalog.json</code>.</p>
<p>An extension release may also name a <code>linux</code> object: a gzipped tar of rootfs files (<code>usr/bin/...</code>, <code>etc/...</code>) for a program, script or dependency. <code>iridium-install</code> stages it with the <code>.rvx</code>, checks both SHA-256 hashes, extracts it to <code>/data/iridium/extensions/&lt;id&gt;/root/</code>, copies the files into the rootfs and keeps backups in <code>backup/</code>. A boot hook in <code>S90conduit</code> calls <code>iridium-install --restore-linux</code> after a rootfs update, and removing the extension restores the old files. The YouTube Music extension carries <code>iridium-youtube-ctl</code>, <code>podium-youtube</code> and <code>podium-ytauth</code> this way. The long-term plan is to distribute Iridium updates through Alpine Package Keeper; packaging Linux components inside extensions is the working mechanism now.</p>
<p>Our Rockbox add-ons are ordinary <code>.rock</code> plugins. Their TSV catalog lists id, name, version, SHA-256, size and filename. Packages and the on-device helper stage native plugins where a build's plugin ABI matches Rockbox 4.0, and generated hypercall plugins for other builds that have a plugin loader: Iridium, Wireless, Bluetooth, Wi-Fi, Wi-Fi setup, Audio Output and YouTube Music. Native plugins include <strong>USB Connect</strong>, the Charge or Connect prompt for Alternative USB mode; open it from Plugins, Applications before you connect the cable. These appear under Plugins, Applications. A fork that removed the plugin loader, such as PodBox 26.12.19, cannot show <code>.rock</code> entries; its host Quick Menu remains available. The Bluetooth and Wi-Fi add-ons are previews. Hold <strong>Power</strong> for 0.5 s (or <strong>Menu/Back + Select/OK</strong> if opted out in <strong>Advanced</strong>) on any firmware to open the Quick Menu.</p>
<p><strong>Update Extensions</strong> is in RepriseOS Get More..., Iridium Get More and the Quick Menu. The RepriseOS extension sends job op <code>40</code> (<code>JOB_OP_UPDATE</code> in <code>repriseOS-extensions/extensions/shared/job.h</code>); the runner maps op 40 to <code>iridium-install --update-all</code> in <code>firmware/runner/s5l8702.c</code>. The backend stages the newest release of every installed extension (following <code>requires</code> and Linux payload changes) plus every Rockbox add-on; <code>--apply</code> installs them while the guest is stopped. The full schema, payload example, environment variables, tests and release workflow are in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/EXTENSIONS.md">docs/EXTENSIONS.md</a>.</p>
<h3>Add your own firmware</h3>
<p>A firmware package is the shared Y2Linux, Iridium and vPod base plus the firmware files. The active contract is one manifest and one experience file; no firmware core patch is needed when the firmware can load an extension or addon. Every package carries the same firmware base, and the experience file only chooses the default boot target and the visible rows.</p>
<pre><code># A Classic 2.0.5-family firmware body and its OS
python3 firmware/make-flash-package.py --experience vpod-reprise --release &lt;unpacked Y2Linux first-install&gt; --radio-firmware &lt;reviewed radio files&gt; --classic-reprise my-body.bin --classic-osos firmware/guest/classic-2.0.5/osos.bin --classic-rvx my-extensions/ --classic-fw firmware/.cache/classic/qemu/Firmware-38.9.0.5 --label "My firmware" --fw-name "My firmware" --no-owner-key --out firmware/out/my-firmware

# A Rockbox fork on the stock Classic slot
python3 firmware/make-flash-package.py --experience vpod-rockbox --release &lt;unpacked Y2Linux first-install&gt; --radio-firmware &lt;reviewed radio files&gt; --classic-rockbox my-fork-ipod6g.zip --label "MyFork" --fw-name "MyFork" --no-owner-key --out firmware/out/my-fork</code></pre>
<p>Use <code>--classic-podbox</code> or <code>--classic-rockpod</code> for those slots, or add a new Rockbox fork to <code>CLASSIC_ROCKBOX_FORKS</code>, <code>EXPERIENCE_PRESETS</code> and the tests. For a pure retail Classic 2.0.5 package use <code>--experience vpod-classic</code>. The package carries <code>MT6582_Android_scatter.txt</code> for SP Flash Tool (use <strong>Download Only</strong>), <code>flash-mtkclient.py</code> for mtkclient, and the same folder as <code>rom_y2.zip</code> for Innioasis Updater CE. The builder never writes the preloader, boot loader, NVRAM or calibration partitions. The full steps for a firmware, with or without a Y2 to test on, are in the <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.agents/skills/y2-ipod-firmware/SKILL.md"><code>y2-ipod-firmware</code></a> skill and <a href="''' + DOC + '''DEVELOPERS.md">docs/DEVELOPERS.md</a>.</p>
<h3>Make the zip from source</h3>
<p>These are the dependencies and commands for a reproducible package on Linux, or in Docker or Colima on macOS. You need Python 3.11 or later, <code>git</code>, <code>curl</code>, <code>unzip</code>, GNU <code>make</code>, e2fsprogs (<code>debugfs</code>, <code>e2fsck</code>, <code>mke2fs</code>) and an ARM cross compiler (<code>arm-linux-gnueabihf-gcc</code>, <code>arm-linux-gnueabihf-objcopy</code>, <code>arm-linux-gnueabihf-nm</code>).</p>
<pre><code>git clone https://github.com/ryan-specter/y2linux-vpod.git
cd y2linux-vpod
tools/fetch-first-install-inputs baseline-326
CROSS=arm-linux-gnueabihf- tools/build-poc.sh
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \\
  firmware/rvx/extension-manager
make -C firmware/rockbox-plugins rocks
python3 tools/pack-own-extensions
python3 firmware/make-flash-package.py --experience vpod-reprise \\
  --release firmware/.cache/ci-inputs/y2linux/Y2Linux-1.0.0-beta.9.3.73-first-install \\
  --radio-firmware firmware/.cache/ci-inputs/radiofw \\
  --classic-reprise firmware/guest/classic-2.0.5/reprise.bin \\
  --classic-osos firmware/guest/classic-2.0.5/osos.bin \\
  --classic-rvx firmware/guest/classic-2.0.5/extensions \\
  --no-owner-key --out firmware/out</code></pre>
<p>The <code>vpod-reprise</code>, <code>vpod-rockbox</code>, <code>vpod-podbox</code>, <code>vpod-rockpod</code>, <code>vpod-classic</code> and <code>iridium</code> experiences use the same builder. Every flavour ships the same host tools, runner, RVX extensions and Rockbox addons; only the curated firmware and its inputs differ. The full recipes are in <a href="''' + DOC + '''EXPERIENCES.md">Experiences</a>, <a href="''' + DOC + '''CLASSIC-REPRISE.md">Classic and RepriseOS</a>, and <a href="''' + DOC + '''PREVIEW.md">the preview guide</a>.</p>
<h3 id="skills">AI agent skills</h3>
<p>The repository carries four developer skills under <code>.agents/skills/</code> (mirrored in <code>.claude/skills/</code> for Claude Code). An agent loads the mission protocol and the matching skill, so a developer can ask for a build, a test session or an extension without repeating the rules.</p>
<ul>
<li><a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.agents/skills/y2-ipod-firmware/SKILL.md"><code>y2-ipod-firmware</code></a>: build a flavour-specific package for any iPod Classic firmware, test it on a Y2 over SSH or build it blind, and label what was not verified.</li>
<li><a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.agents/skills/y2-iridium-lab/SKILL.md"><code>y2-iridium-lab</code></a>: install Iridium Full, connect by SSH, test firmwares with agentic tools, find shared bugs, run the regression gate and open usable PRs.</li>
<li><a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.agents/skills/y2-firmware-extensions/SKILL.md"><code>y2-firmware-extensions</code></a>: write RepriseOS or RevisionOS extensions and Rockbox add-ons that call Linux, and integrate the Linux half with the existing catalogs, downloader and Update Extensions.</li>
<li><a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.agents/skills/y2-firmware-release/SKILL.md"><code>y2-firmware-release</code></a>: package a tested single-firmware flavour as <code>rom_y2.zip</code>, publish it on your own repository and request the optional Innioasis Updater listing.</li>
</ul>
<p>Start with the <a href="''' + DOC + '''DEVELOPERS.md">developer guide</a>. It lists the same three paths as <a href="https://innioasis.app/developers.html">Innioasis Updater for developers</a>, which remains the reference for the publishing and manifest process. The <a href="''' + DOC + '''AI-CONTRIBUTORS.md">AI contributors guide</a> shows an agent the loop end to end: reproduce a bug, try the smallest fix with the tools here, prove what it saw, and send the pull request back to the original repository.</p>
<h3>Upstream first</h3>
<p>Generic fixes belong upstream in the <a href="https://github.com/ryan-specter/y2linux-vpod">vPod Linux tree</a>. A firmware-specific change belongs in that firmware’s own project, or in an ordinary extension or addon written against the documented bridge. Do not fork the runner or patch host tools in a flavour repo. Keep every flavour on the same latest extensions and addons, and test the other firmwares before release.</p>
<p>Any improvement, bug fix or performance enhancement found while testing a firmware is checked for whether it benefits any firmware and, if it does, turned into a usable PR. The PR must be firmware-agnostic: it branches on hardware or protocol state, never on a firmware name or mode, and it must not regress a firmware where the feature already works. Run every firmware on the same path before opening it; a regression blocks the PR until fixed or reverted. Write one problem per PR with the evidence, the smallest change, the checks and what was not checked. The rule is in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/AGENTS.md">AGENTS.md</a> (section 2c) and the checklist is in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.github/PULL_REQUEST_TEMPLATE.md">the pull request template</a>.</p>
<h2>Preview packages and their repositories</h2>
<p>Each preview release is a separate repository with the flashable <code>rom_y2.zip</code>, its release notes and a short build guide:</p>
<ul>
<li><a href="https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19">PodBox preview</a> and <a href="https://y1-community.github.io/podbox-vpod/">site</a></li>
<li><a href="https://github.com/y1-community/rockpod-vpod/releases/tag/5.5">RockPod preview</a> and <a href="https://y1-community.github.io/rockpod-vpod/">site</a></li>
<li><a href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> and <a href="https://y1-community.github.io/repriseos-vpod/">site</a></li>
<li><a href="https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0">Rockbox preview</a> and <a href="https://ryan-specter.github.io/Y2-Rockbox/">site</a></li>
<li><a href="https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5">iPod classic preview</a> and <a href="https://y1-community.github.io/ipod-classic-vpod/">site</a></li>
<li><a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview</a></li>
</ul>
<h3>Package and list your release</h3>
<p>A single-flavour release boots straight into your firmware with your label and splash, and its package folder is the full-install <code>rom_y2.zip</code>. Publish it on your own GitHub repository with a tag equal to the firmware version, <code>rom_y2.zip</code>, <code>SHA256SUMS</code>, short release notes and a README that pins the upstream inputs and gives the exact build command. Keep the repository thin: the release asset, documentation and optional site, never a fork of the runner or host tools.</p>
<p>Listing in Innioasis Updater CE is optional but recommended. The process is documented at <a href="https://innioasis.app/developers.html">https://innioasis.app/developers.html</a>: publish a public repository with <code>rom_y2.zip</code> in its release assets, fork <code>ryan-specter/updater-ce-neo</code>, add the Y2 model entries to <code>slidia_manifest.xml</code>, test the model filters, and open a pull request. The listing is live only after that PR is merged. The <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.agents/skills/y2-firmware-release/SKILL.md"><code>y2-firmware-release</code></a> skill walks through the build, checks, release and listing.</p>
<h2>Build and test</h2>
<pre><code>tools/test-all                 host tests, builds, live checks
firmware/make-flash-package.py the flashable package builder
firmware/build-package.py      an owner-personalised SSH package
tools/hwmap check              the hardware map against its sources
tools/e2e-guest.sh             boot, keys, frames, power</code></pre>
<p>Never write to the preloader, the boot loader, NVRAM or the calibration partitions. The package touches BOOTIMG, RECOVERY, ANDROID and USRDATA and nothing else.</p>
<h2>Read on</h2>
<ul>
<li><a href="''' + DOC + '''DEVELOPERS.md">Develop for Iridium and vPod</a>, the three Y2 paths, agent skills, upstream PR rule, extensions and release</li>
<li><a href="''' + DOC + '''HOW-IT-WORKS.md">How it works</a>, the long version</li>
<li><a href="''' + DOC + '''IRIDIUM-REPRISE-BRIDGE.md">RepriseOS and Linux bridge</a>, the hypercall, jobs and install API</li>
<li><a href="''' + DOC + '''COMPATIBILITY-LAYER.md">Compatibility layer</a>, what the runner promises a guest</li>
<li><a href="''' + DOC + '''CLASSIC-6G.md">Classic 6G</a> and the <a href="''' + DOC + '''HARDWARE-MAP.md">hardware map</a></li>
<li><a href="''' + DOC + '''USB-BRIDGE.md">USB bridge</a> and <a href="''' + DOC + '''USB-SYNC.md">USB sync</a></li>
<li><a href="''' + DOC + '''EXTENSIONS.md">Extensions, Linux payloads and Rockbox add-ons</a>, our package repository, Update Extensions and the zips</li>
<li><a href="''' + DOC + '''GAMES.md">Games</a> and <a href="''' + DOC + '''DESKTOP.md">the desktop</a></li>
</ul>
<p>Choosing between approaches? Read <a href="../classy/">Classy compared with real iPod firmware</a> and the <a href="../cost/">iPod classic restomod cost comparison</a>.</p>
</article>''' +
onward('pink', 'credits/', 'Every address on this page was found by somebody first.', 'Nobody builds this alone.'))


page('repriseos/extensions/', 'RepriseOS extensions: the official catalog and the ones we made', 'Every official RepriseOS extension in one place, with links back to repriseos.com and each source, plus the extensions built here for the Innioasis Y2 and a community lyrics viewer.', 'pink', build_extensions())

page('get/', 'How to get it: Innioasis Updater, the six builds and preview releases', 'How to install RepriseOS, Rockbox and other iPod classic firmwares on the Innioasis Y2. RepriseOS and Rockbox preview releases are in Innioasis Updater CE; other preview builds are on GitHub.', 'lime',
'''<section class="poster lead"><div class="in"><div class="left"><h1>How to get&nbsp;it.</h1><p class="big"><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE.</strong> Open Innioasis Updater CE, pick the firmware you want, and press Install. Other firmwares have preview builds on GitHub, with more set to land in Updater CE.</p><p><strong>These are iPod Classic firmwares for the Innioasis Y2.</strong> The project is for running the firmware you choose, whether that is the iPod software you remember, RepriseOS, Rockbox, or a Rockbox fork. The lists below put forks first, mark RepriseOS and Rockbox as recommended, and keep Iridium Full at the bottom for power users, tinkerers and developers.</p><p><strong>RepriseOS and Rockbox preview releases are in Updater CE now.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future. Testers can try any preview build, open a new issue on ryan-specter/y2linux-vpod, and see every firmware in the table below.</p><p class="updater-actions"><a class="go" href="#preview">Try a preview build</a> <a class="go" href="https://discord.gg/zHrT2zrcek">Discord</a></p></div><div class="right big"><p><strong>The microSD card goes in last.</strong> Take it out, install the firmware, and put the card in when the player has started and asks for it. A new card is erased then, so copy your files off it first.</p><p>This page explains the paths now, so the first start is easy: what each firmware is for, which one to choose in Updater, and why Iridium Full waits at the bottom for power users, tinkerers and developers.</p><p><a href="#card-wipe">Your card</a> / <a href="#updater">The Updater path</a> / <a href="#flavours">Which firmware?</a> / <a href="#preview">Preview development builds</a></p></div></div></section>''' +
scene('pink', '<div class="left"><h2 id="card-wipe">The card goes in&nbsp;last.</h2><p class="big">Put the microSD card in when the new firmware has started. The player asks for it. A new card is erased first, so copy your files off it before that. The player prepares the card for your iPod by itself: its own Linux system keeps only the small space it needs, and the rest goes to your iPod.</p></div><div class="right big"><p>There is nothing to choose. The player asks your name, a name for your iPod, then about Wi-Fi.</p><p>A card that already holds a vPod is kept as it is, with your music on it.</p></div>') +
scene('lime', '<h2 class="off">In Innioasis&nbsp;Updater now.</h2><div class="off big"><p><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub. More firmwares will land in Updater CE in the future. There is nothing to pay for.</p><p class="updater-actions"><a class="go" href="#preview">See all preview builds</a> <a class="go" href="https://discord.gg/zHrT2zrcek">Discord</a></p><p>Installation is the same as any other Y2 firmware: connect the player, open Innioasis Updater CE, choose RepriseOS or Rockbox, and click Install.</p></div>') +
scene('night', '<h2 class="left" id="updater">Pick your firmware. Click&nbsp;Install.</h2><ol class="steps right big"><li>Copy the music and files you want to keep off your Y2 and its microSD card. Then take the card out.</li><li>Connect the Y2 to your computer and open <strong>Innioasis Updater CE</strong>.</li><li>In the firmware list for Y2, choose <strong>RepriseOS</strong> (recommended) or <strong>Rockbox</strong> (recommended). Their preview releases are available now.</li><li>For <strong>PodBox</strong>, <strong>RockPod</strong>, <strong>iPod classic</strong> or <strong>Iridium Full</strong>, use the preview build links in the table below. More firmwares will land in Updater CE in the future. Iridium Full is for power users, tinkerers and developers who want the Linux desktop; for everyday listening, choose RepriseOS or Rockbox.</li><li>Click <strong>Install</strong> and leave the cable alone until the player has started.</li><li>Read <a href="#card-wipe">what happens to the card</a>. Then put it in and follow the questions. Select is <strong>Choose a Network</strong>. Menu is <strong>Don\'t connect</strong>. If it offers newer iPod software, Menu is <strong>Use this version</strong>. A failed download offers <strong>Try Again</strong>.</li></ol>') +
scene('cyan', '<h2 class="left" id="flavours">Six builds, one&nbsp;choice.</h2><p class="big right">RepriseOS, Rockbox, PodBox, RockPod and iPod classic each start straight into their own firmware. Their menus are the firmware’s own; vPod and Iridium sit underneath and make the Y2 act like the iPod it expects. Iridium Full starts at the Iridium menu and adds the Linux desktop.</p>') +
'''<section class="poster" data-poster="paper"><div class="read">
<h2>Which one is for you?</h2>
<div class="scroll"><table><thead><tr><th>Firmware</th><th>What it is</th><th>Who it is for</th></tr></thead><tbody>
<tr><th>PodBox (fork)</th><td>A Rockbox fork by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a> with its own layout and changes. <a href="https://github.com/y1-community/podbox-vpod">Preview repository</a></td><td>Rockbox users who want PodBox.</td></tr>
<tr><th>RockPod (fork)</th><td>A Rockbox fork by <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a> with another take on the classic. <a href="https://github.com/y1-community/rockpod-vpod">Preview repository</a></td><td>Rockbox users who want RockPod.</td></tr>
<tr><th>RepriseOS (recommended)</th><td>The iPod software continued by the RepriseOS team, with our Wi-Fi, Bluetooth, YouTube Music and extension shelf added for the Y2. <a href="https://github.com/y1-community/repriseos-vpod">Preview repository</a></td><td>Most people who want a modern iPod with extra tricks.</td></tr>
<tr><th>Rockbox (recommended)</th><td>The most feature-complete and stable Rockbox port for the Y2, running the stable iPod Classic Rockbox firmware: folders, FLAC and Ogg, deep settings and themes. <a href="https://github.com/ryan-specter/Y2-Rockbox">Preview repository</a></td><td>People with a carefully sorted library and firm opinions about equalizers.</td></tr>
<tr><th>iPod classic</th><td>Apple’s last iPod classic software, version 2.0.5, exactly as it was. <a href="https://github.com/y1-community/ipod-classic-vpod">Preview repository</a></td><td>People who want the original and nothing else.</td></tr>
<tr><th>Iridium Full</th><td>For power users, tinkerers and developers: Iridium Full with the Linux desktop. <a href="https://github.com/ryan-specter/y2linux-vpod">Main repository</a> / <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Preview 0.9.0</a></td><td>People who want Linux on a Y2 and like to tinker. Not the first choice for everyday listening.</td></tr>
</tbody></table></div>
<p><strong>In Innioasis Updater CE now:</strong> RepriseOS and Rockbox preview releases. Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future. One flavour per repository. The package file is always named <code>rom_y2.zip</code>, and the tag is the firmware version.</p>
</div></section>''' +
scene('pink', '<h2 class="off" id="why-iridium">Why is Iridium Full&nbsp;last?</h2><div class="off big"><p>Iridium Full is the toolbox for power users, tinkerers and developers who want the Y2 to be part iPod, part cyberdeck. It installs the Iridium menu and the Linux desktop. It is more than most people need if they just want music in their ears.</p><p>For everyday use, choose RepriseOS or Rockbox in Innioasis Updater CE now, or try another firmware’s preview build from GitHub. Each firmware is its own install, with the same vPod and Iridium support underneath, and it boots straight into the player. Try <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview 0.9.0</a> only if you want the desktop and the developer tools.</p></div>') +
'''<section class="poster" data-poster="paper"><div class="read">
<h2 id="preview">Preview development builds</h2>
<p><strong>Installing a preview means you are testing a brand new emulator.</strong> vPod is a new iPod classic emulator, and Iridium is the Linux distribution that runs it on the Innioasis Y2. The software is still in development and can have bugs. These are the iPod Classic firmwares available to install on an Innioasis Y2, listed as preview development builds for testers. <strong>RepriseOS and Rockbox preview releases are available in Innioasis Updater CE now.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future. Each firmware has its own repository and release notes. Report an issue by opening a new issue on <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">ryan-specter/y2linux-vpod</a>, or <a href="https://discord.gg/zHrT2zrcek">join the Discord</a> and send a message.</p>
''' + preview_notes() + usb_slow('../') + '''
<p>These are previews, not finished releases. The release notes say what changed and what was tested. <a href="../progress/">What works so far</a> has a line for every feature.</p>
<div class="aside"><p><strong>Before any install:</strong> copy your music and anything else you care about off the Y2 and off the microSD card. Then take the card out. It goes in again when the player has started: <a href="#card-wipe">what happens to the card</a>. Keep the player on charge. Do not unplug it while Updater is writing. The first boot can take longer than usual.</p></div>
<h2>If something goes wrong</h2>
<p>If the player does not answer, hold Power for about 10 seconds to restart the Y2, then hold Power for about 1.5 seconds to start it. If Updater cannot see it, try another USB cable or port and keep the player plugged in while Updater looks. Slow transfers afterwards have their own fix: <a href="../troubleshooting/usb/">Alternative USB mode</a>. More help is in <a href="../troubleshooting/">Troubleshooting</a>, the <a href="../guide/">Getting started</a> page and <a href="../examples/">Everyday examples</a>.</p>
<p>Questions, bugs and kind words belong in a <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">new issue</a> on ryan-specter/y2linux-vpod. Bring the firmware name and version when you write.</p>
</div></section>''' +
scene('yellow', '<h2 class="off">That is the whole&nbsp;path.</h2><div class="off big"><p>Choose <strong>RepriseOS</strong> or <strong>Rockbox</strong> in Innioasis Updater CE, click Install, and let it finish. For the other firmwares, use a preview build from GitHub. When the player has started, put the microSD card in and follow the questions. More firmwares will land in Updater CE later. Report issues, and decide which firmware fits your pocket.</p><p class="updater-actions"><a class="go" href="#preview">Try a preview build</a> <a class="go" href="https://discord.gg/zHrT2zrcek">Discord</a> <a class="go" href="../guide/">Getting started</a></p></div>'))

page('credits/', 'Nobody builds this alone: the people behind Iridium and vPod', 'Iridium and vPod are made with AI coding tools Claude, Antigravity, Freebuff and Grok Build. These are the people and projects whose work made that possible.', 'pink',
'''<section class="poster lead"><div class="in"><h1>Nobody builds this&nbsp;alone.</h1><p class="big left">Iridium and vPod are designed and developed by <strong><a href="https://ko-fi.com/teamslide">Ryan Specter</a></strong> with AI coding tools (agentic development tools): <strong>Claude</strong>, <strong>Antigravity</strong>, <strong>Freebuff</strong> and <strong>Grok Build</strong>. Everything below was there first, and most of it was made at night, for nothing, by people who simply wanted their music player to live.</p></div></section>''' +
scene('night', '<h2 class="left5">The ones who kept the iPod&nbsp;alive.</h2><ul class="names right7">'
 '<li><strong><a href="https://www.rockbox.org">Rockbox</a></strong>Since 2001, hundreds of contributors. It runs here as itself. Its sound filters, by <a href="https://www.rockbox.org/">Thom Johansen</a>, <a href="https://www.rockbox.org/">Bertrik Sikken</a>, <a href="https://www.rockbox.org/">Michael Sevakis</a>, <a href="https://www.rockbox.org/">Jeffrey Goode</a> and <a href="https://www.rockbox.org/">Chiwen Chang</a>, also live on in the equalizer you find in RepriseOS. GPL.</li>'
 '<li><strong><a href="https://repriseos.com">RepriseOS</a></strong><a href="https://repriseos.com">lgreitis, Paul-Vincent Roll, Alex Ball</a> and their contributors. The iPod’s software with a future, the SDK our additions are written with, and Folder Sync. GPL-3.0.</li>'
 '<li><strong><a href="https://github.com/spirk0/retailos-y1">spirk0, retailos-y1</a></strong>Showed first that the iPod’s software can run natively on one of these little players. Parts of vPod’s runner grew out of it. GPL-2.0.</li></ul>') +
scene('orange', '<ul class="names left">'
 '<li><strong><a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a></strong><a href="https://github.com/SchulzCode/Y2Linux">Luca (SchulzCode) and Jonas Sevcik</a>. The Linux that starts when you press the button. Without it the Y2 is a closed box.</li>'
 '<li><strong><a href="https://github.com/y1-community/Y2Reborn">Y2Reborn</a></strong>From the same workshop: proof that the Y2 deserves better software.</li>'
 '<li><strong><a href="https://github.com/y1-community">Solar</a></strong>The y1-community. Its drawings of the player’s buttons are ours too: the round OK in our menus, and the four symbols on the wheel you see on this site.</li><li><strong><a href="https://innioasis.com">Innioasis</a></strong>They make the Y2. The picture of the silver player on these pages is theirs, cut out and with a new screen.</li></ul><h2 class="right">The ones who opened the&nbsp;player.</h2>') +
scene('yellow', '<h2 class="left5">The ones who read the&nbsp;chip.</h2><ul class="names right7">'
 '<li><strong><a href="https://chikuma.ringum.net">Chikuma</a></strong><a href="https://chikuma.ringum.net">manz</a>. A clean-room study of the iPod classic’s hardware and firmware, from the processor registers to the boot chain, written down so the rest of us could understand the machine. He also wrote x17 and sosumi along the way.</li>'
 '<li><strong><a href="https://terminalbytes.com/reverse-engineering-ipod-classic-mikey-chip">Hemant Kumar</a></strong>Who cracked Mikey, the undocumented chip behind the headphone remote, and wrote the first working Rockbox driver for it. His register map and notes taught us how the remote and microphone are really wired.</li>'
 '<li><strong><a href="https://github.com/davidmonterocrespo24/qemu-ipod-classic">qemu-ipod-classic</a></strong><a href="https://github.com/davidmonterocrespo24/qemu-ipod-classic">David Montero Crespo</a>’s emulated classic. When ours wouldn’t wake up, we listened to how his did. GPL-2.0.</li>'
 '<li><strong><a href="https://github.com/xXJSONDeruloXx/fliwheel">fliwheel</a></strong><a href="https://github.com/xXJSONDeruloXx/fliwheel">xXJSONDeruloXx</a>’s click-wheel game runtime. Its research informed how vPod handles game execution and input. GPL-3.0.</li>'
 '<li><strong><a href="https://github.com/daniel5151/clicky">clicky</a></strong><a href="https://github.com/daniel5151/clicky">daniel5151</a>’s Rust iPod emulator. Its PP502x findings helped confirm hardware contracts across the chip family.</li>'
 '<li><strong><a href="https://freemyipod.org">freemyipod</a></strong>Years of patient digging into what Apple never wrote down.</li>'
 '<li><strong><a href="https://sourceforge.net/projects/ogl-es/">Vincent Mobile 3D Rendering Library</a></strong><a href="https://sourceforge.net/u/hmwill/profile/">Hans-Martin Will</a> wrote it for tiny devices. It’s inside the iPod’s own software, behind Cover Flow and the games.</li></ul>') +
scene('cyan', '<h2 class="left">The ones who lent us their&nbsp;tools.</h2><ul class="names left">'
 '<li><strong><a href="https://github.com/norocoral/nugget-y1">nugget-y1</a></strong><a href="https://github.com/norocoral">norocoral</a>. The AAC decoder build that showed a player this small can decode in software, and ideas for YouTube Music.</li>'
 '<li><strong><a href="https://github.com/knik0/faad2">FAAD2</a> and <a href="https://github.com/lieff/minimp3">minimp3</a></strong><a href="https://github.com/knik0/faad2">M. Bakker</a>, and <a href="https://github.com/lieff/minimp3">lieff</a>. Every AAC and every MP3 you hear.</li>'
 '<li><strong><a href="https://github.com/nothings/stb">stb_image</a></strong><a href="https://github.com/nothings/stb">Sean Barrett</a>. Album covers, in one file.</li>'
 '<li><strong><a href="https://github.com/adobe-fonts/source-sans">Source Sans</a></strong><a href="https://github.com/adobe-fonts/source-sans">Adobe</a>. The letters you are reading.</li></ul>') +
scene('lime', '<h2 class="off">And the ones who made us want&nbsp;to.</h2><p class="big off"><a href="https://github.com/ClassyPlayer/Classy">Classy</a> by <a href="https://github.com/ClassyPlayer/Classy">Henrique Ferrolho, Jonasz Potoniec and Jaejoong Lee</a>. <a href="https://github.com/jarvissax/rondo">Rondo</a> by <a href="https://github.com/jarvissax/rondo">jarvissax</a>, whose ideas shaped YouTube Music and the wheel keyboard. <a href="https://github.com/anthonyfletcher/podbox">PodBox</a> by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a> and <a href="https://github.com/nuxcodes/rockpod">RockPod</a> by <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a>, and everybody on a forum who answered a question about a hard disk connector in 2011.</p><p class="big off">Is your name missing, or did we get something wrong? <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">Tell us and we’ll fix it.</a> The exact licences are in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/licenses/THIRD-PARTY.md">the licence file</a>.</p>') +
scene('cyan', '<h2 class="left">The list is in your&nbsp;pocket too.</h2><p class="big left">Settings &gt; About &gt; Credits on Iridium, Settings &gt; Legal &gt; Credits in RepriseOS and Plugins &gt; Applications &gt; Credits in Rockbox scroll the same list: every supporter, the open source projects vPod and Iridium have donated to, the projects they are built with, and how to support the work at <a href="https://ko-fi.com/teamslide">ko-fi.com/teamslide</a>. The list is built into the player and refreshes over Wi-Fi when online.</p>') +
onward('night', '', 'That’s everyone.', 'Turn the wheel again.'))


page('classy/', 'Classy compared with real iPod firmware on the Y2', 'Classy is an Android launcher that recreates the iPod Classic look. Iridium and vPod run real Apple, RepriseOS and Rockbox firmware on the Innioasis Y2 with extensions and add-ons. Here is an honest comparison.', 'cyan',
scene('cyan', '''<div class="left"><h1>Two ways to get the iPod look on a&nbsp;Y2.</h1><p class="big">One draws an iPod on Android. The other runs iPod firmware itself.</p></div><div class="right big"><p><strong><a href="https://github.com/ClassyPlayer/Classy">Classy</a></strong> is a custom Android launcher and firmware project with a fork of JJ Launcher that recreates the iPod Classic look on the Y2 and Y1. It is GPLv3 and its source is public. It does not run iPod firmware.</p><p><strong>Iridium and vPod</strong> run the real iPod Classic, RepriseOS and Rockbox firmware on the same Y2 hardware. That brings the original menus and wheel behavior, the RepriseOS extension catalog, our own extensions and Linux payloads, and Rockbox add-ons for every fork.</p></div>''') +
'''<article class="read">
<p class="note">This is a comparison of two different designs, not a claim that one is always better. Classy is a lightweight Android interface that looks like an iPod; Iridium and vPod are an emulator and Linux distribution that execute real iPod firmware. They solve different problems. Details about Classy come from its public project, and features change, so read its repository for the current device support and apps.</p>
<h2>What each one is</h2>
<p><strong>Classy.</strong> Classy is an Android application and custom launcher/firmware project, with a fork of JJ Launcher, built to make an Innioasis Y2 or Y1 look and feel like an iPod Classic. It draws iPod-style menus and screens in Android. It is a skin and launcher, not Apple's iPod software: it does not load Apple's 2.0.5 firmware, RepriseOS or Rockbox, and it does not use the RepriseOS extension format.</p>
<p><strong>Iridium and vPod.</strong> vPod is an iPod Classic emulator that executes real ARM firmware for the S5L8702 on the Y2's CPU. Iridium is the Linux distribution underneath it, forked from Y2Linux. Each flavour starts its own firmware: Apple iPod Classic 2.0.5, RepriseOS 0.5.5, Rockbox 4.0, PodBox or RockPod. The firmware supplies its own menus, click wheel behavior, audio path and USB identity; Iridium supplies storage, radio, power and the extension bridge. Every flavour in our preview releases ships the same extensions, own package catalog, Linux payloads, Rockbox add-ons and HFS+ fixes.</p>
<h2>Feature comparison</h2>
<div class="scroll"><table>
<thead><tr><th>What you get</th><th>Classy (Android launcher and firmware)</th><th>Iridium + vPod (real iPod firmware)</th></tr></thead>
<tbody>
<tr><th>What is actually running</th><td>An Android launcher and ROM fork that recreates the iPod Classic look</td><td>Real iPod firmware executed by vPod on Linux: Apple, RepriseOS and Rockbox family firmware</td></tr>
<tr><th>Apple iPod Classic 2.0.5</th><td>Look-alike interface, not Apple's firmware</td><td>Yes, the real 2.0.5 firmware in the iPod classic flavour</td></tr>
<tr><th>RepriseOS 0.5.5</th><td>No</td><td>Yes, including RepriseOS Get More and its extension support</td></tr>
<tr><th>Rockbox 4.0, PodBox and RockPod</th><td>No</td><td>Yes, each as its own preview flavour</td></tr>
<tr><th>Official RepriseOS extension catalog</th><td>No; Android launcher features are separate from RepriseOS extensions</td><td>Yes, read from the same catalog the RepriseOS Installer desktop app uses</td></tr>
<tr><th>Our own extension repository</th><td>No</td><td>Yes, packaged in <code>repriseOS-extensions/packages/</code> and embedded in every zip at <code>/data/podium/own-extensions/</code></td></tr>
<tr><th>Update Extensions</th><td>No equivalent for RepriseOS or Rockbox add-ons</td><td>Yes, in RepriseOS Get More, Iridium Get More and the Quick Menu; updates installed extensions and all our Rockbox add-ons</td></tr>
<tr><th>Our Y2 extensions</th><td>Android apps or launcher features instead</td><td>Wi-Fi, Bluetooth, YouTube Music, Credits, Power Off, Get More, Update RepriseOS and ExtDiag as RepriseOS extensions. Voice Memos can’t record yet</td></tr>
<tr><th>Linux programs inside extensions</th><td>Android apps, not RepriseOS Linux payloads</td><td>Extension releases can carry a tar.gz of programs, scripts and dependencies that self-stage, restore after a rootfs update and back up old files</td></tr>
<tr><th>Rockbox add-ons</th><td>No Rockbox</td><td>Our .rock add-ons install into every .rockbox and .rockbox-* profile whose build has a plugin loader; PodBox 26.12.19 has none. Bluetooth and Wi-Fi add-ons are previews; hold Power for 0.5 s (or Menu/Back + Select/OK if opted out in Advanced) for the Quick Menu on any firmware</td></tr>
<tr><th>Click-wheel games and homebrew</th><td>Depends on what apps the launcher offers; not the iPod game catalog</td><td>Click-wheel games from our repository plus RepriseOS homebrew games and apps from the same catalog as the desktop installer</td></tr>
<tr><th>Finder, iTunes, Apple Devices and Rhythmbox sync</th><td>Android file transfer is not the iPod firmware's USB stack; check Classy's docs for its transfer options</td><td>Yes, as a real iPod, through Default passthrough. If Default feels slow, <a href="../troubleshooting/usb/">switch to Alternative USB mode</a>; it has a <a href="../progress/#limits">known problem</a> today</td></tr>
<tr><th>Menus, Cover Flow and wheel</th><td>Recreated in Android</td><td>Drawn and handled by the actual firmware</td></tr>
<tr><th>Bluetooth and Wi-Fi hardware</th><td>Android platform features; use depends on the launcher</td><td>Y2 radio services exposed to the guest through extensions and Quick Menu; Bluetooth has a <a href="../progress/#limits">known problem</a> today</td></tr>
<tr><th>YouTube Music</th><td>Depends on which Android apps are installed</td><td>Our YouTube Music extension and its Linux helper download songs and whole playlists into the iPod’s own library</td></tr>
<tr><th>Updates</th><td>Follow Classy's Android release process</td><td>Y2Linux/Iridium signed update channel, Update RepriseOS, Update Extensions and live extension catalogs</td></tr>
<tr><th>Linux desktop</th><td>No</td><td>Yes, the Iridium desktop is included in Iridium Full</td></tr>
<tr><th>FM radio and voice recording in the iPod UI</th><td>Depends on Android apps and hardware support</td><td>FM radio runs in Alt mode and native RepriseOS On mode with 3.5 mm headphones (physical unplug and listening checks still open). Voice recording does not work yet; see <a href="../ipod-classic/#not-yet">where both stand</a> and <a href="../progress/">the progress page</a></td></tr>
<tr><th>Licence and source</th><td>GPLv3 Android project</td><td>Open project code with GPL-3.0 components and respect for each firmware's own licence</td></tr>
</tbody></table></div>
<h2>Where Classy makes sense</h2>
<p>Choose Classy if you mainly want an Android player that looks like an iPod, if you prefer a launcher to emulation, or if you do not need Apple firmware, RepriseOS extensions, Rockbox or the iPod USB identity. It is a focused project by its own authors, it is open source under GPLv3, and for a simple iPod-style Android front end it avoids the overhead of running another operating system inside Android.</p>
<h2>Where real iPod firmware makes sense</h2>
<p>Choose Iridium and vPod if you want the real iPod, RepriseOS, or Rockbox firmware running on a Y2: the extension catalog, Get More, Update Extensions, Linux payloads, Rockbox add-ons, click-wheel games and native iPod sync. It is also the only option here that runs Apple's 2.0.5 menus and Cover Flow directly.</p>
<p>Both routes are valid. The honest difference is scope: Classy recreates the look inside Android, while Iridium and vPod bring the real firmware and its software and add-ons to the Y2 hardware. Our releases are previews. <a href="../progress/">What works so far</a> says what works on a real Y2 and what doesn’t yet.</p>
<p class="small">Classy project: <a href="https://github.com/ClassyPlayer/Classy">ClassyPlayer/Classy on GitHub</a>. Correct something here by <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">opening an issue</a>.</p>
</article>''' +
onward('cyan', 'cost/', 'What does a restomod cost?', 'iPod Classic vs Y2 costs') +
onward('pink', 'developers/', 'Take the back off.', 'For developers'))

page('cost/', 'iPod classic restomod vs Innioasis Y2: cost comparison', 'What an iPod Classic restomod really costs next to an Innioasis Y2 running free Iridium and vPod software: batteries, storage, adapters, cases, Bluetooth mods, mail-in services and local prices.', 'lime',
scene('lime', '''<div class="left"><h1>Restore an iPod, or start with a&nbsp;Y2?</h1><p class="big">One costs more than the player. The other already has Wi-Fi and Bluetooth inside.</p></div><div class="right big"><p>An iPod Classic restomod means buying a used player, opening it and fitting a new battery, a storage adapter and a memory card. Many also fit a new case or a Bluetooth mod. A <strong>Y2 plus Iridium and vPod</strong> is a new device at a lower entry price, with Wi-Fi, Bluetooth, USB-C and a microSD slot built in, and our software is free.</p><p>The tables below compare the real cost of both routes in US dollars and in local currencies for several markets.</p></div>''') +
'''<article class="read">
<p class="note">Prices are hardcoded examples gathered from public listings, maker stores and mod-service pages on 23 December 2026. They are not live quotes and are not affiliated links. Shipping, tax and import duty are excluded unless noted, used-player condition varies, and some services include a donor iPod while others do not. Local prices outside the US are approximate conversions or local listings; treat them as a budget guide and check the current price before buying. Our software is free and open source, so the Y2 side is hardware plus a memory card only.</p>
<h2>The short answer</h2>
<p>A basic Y2 with Iridium and vPod costs about <strong>$66 to $80</strong> before a microSD card. A typical used iPod Classic 7th generation, iFlash adapter, 128GB card and new battery costs roughly <strong>$205 to $231</strong> before a case or Bluetooth, and a pre-modded unit ranges from about <strong>$194 to $598</strong>. Adding Bluetooth to a restomod costs another <strong>$149 to $225</strong>. We found no integrated Wi-Fi mod for the iPod Classic. The Y2 has both Wi-Fi and Bluetooth built in.</p>
<h2>What is inside a typical US restomod</h2>
<div class="scroll"><table>
<thead><tr><th>Part</th><th>Typical US price</th><th>Notes</th></tr></thead>
<tbody>
<tr><th>Innioasis Y2</th><td>$66 to $80</td><td>New Android player with Wi-Fi, Bluetooth, 480x360 screen, click wheel and microSD slot. Iridium and vPod are free.</td></tr>
<tr><th>microSD card, 128GB</th><td>$17</td><td>Used in both routes. 256GB about $52, 512GB about $90, 1TB about $207.</td></tr>
<tr><th>Used iPod Classic 7th generation</th><td>$143 to $153</td><td>Condition, disk health and included accessories vary. Older 5th/6th generation units can be cheaper but may need more work.</td></tr>
<tr><th>iFlash storage adapter</th><td>$37 to $46 (from £29 to £36)</td><td>Replaces the mechanical hard disk with a card adapter. A 1TB card needs a compatible adapter.</td></tr>
<tr><th>Replacement battery</th><td>$8.49 to $14.89</td><td>Opening the case is required, and the old adhesive and clips can be damaged.</td></tr>
<tr><th>Replacement case or faceplate</th><td>$39 to $99</td><td>Optional. BoxyPixel and similar metal or clear cases cost this range.</td></tr>
<tr><th>Bluetooth upgrade</th><td>$149 to $224.99</td><td>Extra for a restomod. The Y2 has Bluetooth built in.</td></tr>
<tr><th>Integrated Wi-Fi mod</th><td>None found</td><td>No integrated Wi-Fi mod for the iPod Classic was found at the time of writing. The Y2 has Wi-Fi built in.</td></tr>
<tr><th>Pre-modded iPod Classic</th><td>$193.99 to $597.97</td><td>Ready-made units with new battery, storage and sometimes Bluetooth or a new case.</td></tr>
<tr><th>Mail-in restomod service</th><td>$139.90 to $382.98</td><td>Service price in the US. Check whether a donor iPod, card and Bluetooth are included.</td></tr>
</tbody></table></div>
<h2>Example builds compared</h2>
<div class="scroll"><table>
<thead><tr><th>Build</th><th>US price</th><th>What you get</th></tr></thead>
<tbody>
<tr><th>Y2 + 128GB card</th><td>$83 to $97</td><td>Iridium and vPod with six separate firmware builds for the Apple, RepriseOS and Rockbox family, Wi-Fi, Bluetooth, USB-C, click-wheel emulation, extensions and Rockbox add-ons. Software is free.</td></tr>
<tr><th>Y2 + 1TB card</th><td>$273 to $287</td><td>Same software and hardware, with a 1TB microSD card in the accessible slot.</td></tr>
<tr><th>Used iPod 7th gen + iFlash + 128GB card + battery</th><td>$205 to $231</td><td>A restored original iPod. Add $39 to $99 for a new case, and $149 to $224.99 for Bluetooth.</td></tr>
<tr><th>Used iPod 7th gen + iFlash + 1TB card + battery</th><td>$395 to $422</td><td>Largest storage build before cosmetic work or Bluetooth. Still no integrated Wi-Fi.</td></tr>
<tr><th>Pre-modded 128GB iPod</th><td>$194 to $598</td><td>Convenience of a finished unit, with a wide spread depending on storage, case and Bluetooth.</td></tr>
<tr><th>Mail-in restomod</th><td>$140 to $383 plus donor/parts</td><td>You supply a player or parts unless the listing says otherwise. Check the scope carefully.</td></tr>
</tbody></table></div>
<h2>Local prices for several markets</h2>
<p>These hardcoded prices are for a quick local comparison. US figures come from the listings above. Other markets mix local retail prices where seen with approximate conversions from the US figures, so ranges are deliberately broad.</p>
<div class="scroll"><table>
<thead><tr><th>Item</th><th>United States</th><th>United Kingdom</th><th>Germany</th><th>Canada</th><th>Australia</th><th>India</th></tr></thead>
<tbody>
<tr><th>Innioasis Y2</th><td>$66 to $80</td><td>£65.99 to £87.73</td><td>€70.99</td><td>C$95.99</td><td>A$101.99</td><td>₹6,500 to ₹9,500 (importer estimate)</td></tr>
<tr><th>Used iPod Classic 7th gen</th><td>$143 to $153</td><td>£110 to £150 approx.</td><td>€135 to €175 approx.</td><td>C$195 to C$240 approx.</td><td>A$215 to A$260 approx.</td><td>₹12,000 to ₹18,000 approx.</td></tr>
<tr><th>Pre-modded iPod Classic</th><td>$193.99 to $597.97</td><td>£129.99 to £239.99</td><td>€180 to €550 approx.</td><td>C$300 to C$850</td><td>A$549 to A$749</td><td>₹8,999 to ₹23,999</td></tr>
<tr><th>Mail-in restomod service</th><td>$139.90 to $382.98</td><td>£95 to £325</td><td>€177.50 example (NL)</td><td>C$190 to C$520 approx.</td><td>A$220 to A$580 approx.</td><td>Not tracked</td></tr>
<tr><th>iFlash storage adapter</th><td>$37 to $46</td><td>£29 to £36</td><td>€34 to €42 approx.</td><td>C$50 to C$62 approx.</td><td>A$56 to A$69 approx.</td><td>₹3,200 to ₹4,200 approx.</td></tr>
<tr><th>Replacement battery</th><td>$8.49 to $14.89</td><td>£8 to £14 approx.</td><td>€9 to €16 approx.</td><td>C$12 to C$22 approx.</td><td>A$14 to A$25 approx.</td><td>₹700 to ₹1,500 approx.</td></tr>
<tr><th>128GB microSD card</th><td>$17</td><td>£14 to £22 approx.</td><td>€16 to €24 approx.</td><td>C$24 to C$34 approx.</td><td>A$26 to A$38 approx.</td><td>₹1,400 to ₹2,100 approx.</td></tr>
<tr><th>256GB microSD card</th><td>$52</td><td>£42 to £58 approx.</td><td>€48 to €66 approx.</td><td>C$72 to C$94 approx.</td><td>A$78 to A$105 approx.</td><td>₹4,200 to ₹5,500 approx.</td></tr>
<tr><th>512GB microSD card</th><td>$90</td><td>£72 to £98 approx.</td><td>€82 to €112 approx.</td><td>C$122 to C$162 approx.</td><td>A$135 to A$180 approx.</td><td>₹7,500 to ₹10,000 approx.</td></tr>
<tr><th>1TB microSD card</th><td>$207</td><td>£165 to £225 approx.</td><td>€188 to €258 approx.</td><td>C$280 to C$372 approx.</td><td>A$310 to A$415 approx.</td><td>₹17,000 to ₹22,000 approx.</td></tr>
<tr><th>Replacement case or faceplate</th><td>$39 to $99</td><td>£32 to £82 approx.</td><td>€36 to €94 approx.</td><td>C$54 to C$140 approx.</td><td>A$60 to A$155 approx.</td><td>₹3,500 to ₹9,000 approx.</td></tr>
<tr><th>Bluetooth upgrade</th><td>$149 to $224.99</td><td>£118 to £185 approx.</td><td>€138 to €215 approx.</td><td>C$205 to C$315 approx.</td><td>A$228 to A$350 approx.</td><td>₹12,500 to ₹19,000 approx.</td></tr>
<tr><th>Integrated Wi-Fi mod</th><td>None found</td><td>None found</td><td>None found</td><td>None found</td><td>None found</td><td>None found</td></tr>
</tbody></table></div>
<h2>Integrated Bluetooth and Wi-Fi are the gap modding cannot close</h2>
<p>A restomod can add Bluetooth through an internal receiver or transmitter, typically for <strong>$149 to $224.99</strong> on top of the rebuild. That is an add-on with its own pairing and charging behavior. No integrated Wi-Fi mod for the iPod Classic was found, so a restored iPod stays offline unless another device shares a connection. The Y2 ships with Wi-Fi and Bluetooth, a USB-C data port and an accessible microSD slot. On the software side, Iridium and vPod turn those radios into services that extensions and Rockbox plugins can use: Wi-Fi setup, Bluetooth pairing, YouTube Music downloads, wireless audio and the extension catalog all reuse hardware that is already there.</p>
<h2>What the money buys beyond the parts</h2>
<div class="scroll"><table>
<thead><tr><th>Question</th><th>iPod Classic restomod</th><th>Innioasis Y2 + Iridium and vPod</th></tr></thead>
<tbody>
<tr><th>Opening the case and soldering</th><td>Usually required for battery, storage adapter and Bluetooth; mail-in service costs extra</td><td>None. Flash the player, insert a microSD card and follow setup</td></tr>
<tr><th>Battery condition</th><td>Depends on the new cell and the installer; old adhesive and clips are a risk</td><td>New device battery; the Y2 powers the emulated iPod</td></tr>
<tr><th>Storage access</th><td>Open the case and replace the adapter or card</td><td>microSD slot on the outside; card moves between Y2 units</td></tr>
<tr><th>Bluetooth</th><td>Extra $149 to $224.99 mod or external transmitter</td><td>Built in</td></tr>
<tr><th>Wi-Fi</th><td>No integrated mod found</td><td>Built in</td></tr>
<tr><th>Software and updates</th><td>Stock Apple 2.0.5 or community Rockbox; no RepriseOS extension catalog on original hardware in this project</td><td>Apple 2.0.5, RepriseOS, Rockbox, PodBox, RockPod, extensions, Linux payloads and Rockbox add-ons, with Update Extensions</td></tr>
<tr><th>Original hardware feel</th><td>Genuine Apple wheel, DAC, 30-pin accessories and case; some owners value this most</td><td>Y2 body, screen, wheel and radios with emulated iPod firmware; not original Apple hardware</td></tr>
<tr><th>Repair and support</th><td>Parts and mail-in services are available; older players may fail elsewhere</td><td>New hardware warranty and a community project; the software is a preview</td></tr>
</tbody></table></div>
<p>So the fair summary is not that one device wins every time. If you want an original Apple iPod with new parts inside, a restomod is the only way to keep that hardware, and the cost reflects the donor player, skilled work and add-ons. If you want the iPod firmware experience with Wi-Fi, Bluetooth, a memory card slot, modern charging and free, extensible software, the Y2 plus Iridium and vPod costs less before you add Bluetooth or a case to an iPod. <a href="../progress/">What works so far</a> says what works on a Y2 today.</p>
<p class="small">Prices checked 23 December 2026. Sources include public retail, marketplace, maker-store and mod-service listings; local figures outside the US are approximate. Corrections are welcome by <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">opening an issue</a>.</p>
</article>''' +
onward('lime', 'classy/', 'Another approach: an Android iPod launcher.', 'Classy compared') +
onward('cyan', 'get/', 'Ready to pick a firmware?', 'How to get it'))
