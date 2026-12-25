"""The words and pictures of every page except the home page (home.html). Run gen.py after a change."""
DOC = 'https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/'
def img(src, w, h, alt, up='../assets/', cap='', cls='frame', lazy=True):
    return '<figure class="%s"><img src="%s%s" width="%d" height="%d"%s alt="%s">%s</figure>' % (cls, up, src, w, h, ' loading="lazy"' if lazy else ' fetchpriority="high"', alt, '<figcaption>%s</figcaption>' % cap if cap else '')
def y2(src, w, h, alt, up='../assets/'):
    """The silver player with one captured picture on its screen."""
    return ('<div class="player"><img class="y2" src="%sy2.webp" srcset="%sy2-611.webp 611w, %sy2.webp 1222w" sizes="(min-width: 56rem) 40rem, 84vw" width="1222" height="1979" fetchpriority="high" alt="">'
            '<div class="screen"><img src="%s%s" width="%d" height="%d" alt="%s"></div></div>' % (up, up, up, up, src, w, h, alt))
def lead(h1, big, pic, cls='left', side='right', go=''):
    return '<section class="poster lead"><div class="in"><div class="%s"><h1>%s</h1><p class="big">%s</p>%s</div><div class="%s">%s</div></div></section>' % (cls, h1, big, go, side, pic)
def scene(colour, inner): return '<section class="poster" data-poster="%s"><div class="in">%s</div></section>' % (colour, inner)
def day(name, colour, h2, story, path, pic='', kind='', side='right'):
    """One day of the week: what happens, and the buttons that make it happen."""
    steps = '<ol class="path" aria-label="What to press">%s</ol>' % ''.join('<li>%s</li>' % i for i in path)
    return '<section class="poster %s" id="%s" data-poster="%s"><div class="in"><div class="left"><h2>%s</h2><p class="big">%s</p>%s</div>%s</div></section>' % (kind, name, colour, h2, story, steps, '<div class="%s">%s</div>' % (side, pic) if pic else '')
def strip(items, up='../assets/'): return '<ul class="strip">%s</ul>' % ''.join('<li>%s</li>' % img(i[0], i[1], i[2], i[3], up=up, cap=i[4]) for i in items)
def onward(colour, href, small, big, up='../'):
    target = href if href.startswith(('http://', 'https://', '../', './')) else up + href
    return '<a class="onward" data-poster="%s" href="%s"><span>%s</span><strong>%s</strong></a>' % (colour, target, small, big)
PREVIEW_LINKS = (
    '<a href="https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19">PodBox</a>, '
    '<a href="https://github.com/y1-community/rockpod-vpod/releases/tag/5.5">RockPod</a>, '
    '<a href="https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5">iPod classic</a> and '
    '<a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full</a>'
)

def updater_lander(firmware, colour, repo, tag):
    """The clear install path shown on every iPod classic firmware lander."""
    in_updater = firmware in ('RepriseOS', 'Rockbox')
    if in_updater:
        steps = ('<p class="small">In Innioasis Updater CE:</p><ol class="steps"><li>Connect your Y2 to your computer and open <strong>Innioasis Updater CE</strong>.</li>'
                 '<li>Choose <strong>%s</strong> in the firmware list for Y2.</li>'
                 '<li>Click <strong>Install</strong> and leave the cable alone until the player finishes.</li>'
                 '<li>Put the microSD card in if it is out. Then follow the first-start questions: your name, which computer, the card, then Wi-Fi. Select is <strong>Choose a Network</strong>. Menu is <strong>Don\'t connect</strong>.</li></ol>')
        actions = ('<p class="updater-actions"><a class="go" href="../get/#updater">Install steps</a> <a class="go" href="%s/releases/tag/%s">Preview release</a> <a class="go" href="../get/#preview">All preview builds</a> <a class="go" href="%s">Discord</a></p>')
        status = ('<p><strong>%s preview release is available for the Innioasis Y2 in Innioasis Updater CE.</strong> '
                  'Preview builds for %s are on GitHub. Firmwares for PodBox, RockPod, iPod classic and Iridium Full will land in Updater CE in the future. '
                  'Report issues by <a href="%s">opening a new issue</a>. %s</p>')
        return scene(colour, '<h2 class="left" id="get-it">Get it in Innioasis&nbsp;Updater.</h2><div class="right big">'
            '<p><strong>This is iPod classic firmware.</strong> %s is made for iPod classic hardware. vPod lets that same firmware run on your Innioasis Y2, and Innioasis Updater CE installs it for you.</p>'
            '<p><strong>Flash first. Then the card.</strong> The flash writes the player and leaves the microSD card as it is. Put the card in if it is not already there, then follow the questions on the player. A new card is set up on that first start, so copy your music off first. A card that already holds a vPod is kept as it is. With no card, the player asks you to put one in.</p>'
            % firmware + steps % firmware + actions % (repo, tag, DISCORD_HREF)
            + status % (firmware, PREVIEW_LINKS, NEW_ISSUE, DISCORD) + '</div>')
    steps = ('<p><strong>This preview is on GitHub.</strong> RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE now. '
             '%s is not in Updater CE yet. Download this preview from its release below; more firmwares will land in Updater CE in the future.</p>')
    actions = ('<p class="updater-actions"><a class="go" href="%s/releases/tag/%s">Preview release</a> <a class="go" href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> '
               '<a class="go" href="https://github.com/y1-community/rockbox-vpod/releases/tag/4.0">Rockbox preview</a> <a class="go" href="../get/#preview">All preview builds</a> <a class="go" href="%s">Discord</a></p>')
    status = ('<p><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE now.</strong> '
              'Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub. More firmwares will land in Updater CE in the future. '
              'Report issues by <a href="%s">opening a new issue</a>. %s</p>')
    return scene(colour, '<h2 class="left" id="get-it">Get this preview.</h2><div class="right big">'
        '<p><strong>This is iPod classic firmware.</strong> %s is made for iPod classic hardware. vPod lets that same firmware run on your Innioasis Y2.</p>'
        '<p><strong>Flash first. Then the card.</strong> The flash writes the player and leaves the microSD card as it is. Put the card in if it is not already there, then follow the questions on the player. A new card is set up on that first start, so copy your music off first. A card that already holds a vPod is kept as it is. With no card, the player asks you to put one in.</p>'
        % firmware + steps % firmware + actions % (repo, tag, DISCORD_HREF) + status % (NEW_ISSUE, DISCORD) + '</div>')

# Invite from Ryan Specter, checked 23 December 2026: Discord API guild "Innioasis / Timmkoo mod community".
DISCORD_HREF = 'https://discord.gg/zHrT2zrcek'
NEW_ISSUE = 'https://github.com/ryan-specter/y2linux-vpod/issues/new'
DISCORD = '<strong>Discord:</strong> <a href="%s">Innioasis / Timmkoo mod community</a>.' % DISCORD_HREF
FREEZE = DOC + 'CODE-FREEZE.md'
PREVIEWS = (
    ('PodBox (fork)', 'A Rockbox fork by Anthony Fletcher, with its own layout and changes.',
     'https://github.com/y1-community/podbox-vpod', '26.12.19'),
    ('RockPod (fork)', 'A Rockbox fork by nuxcodes, with another take on the classic.',
     'https://github.com/y1-community/rockpod-vpod', '5.5'),
    ('RepriseOS (recommended)', 'The iPod software continued, with Wi-Fi, Bluetooth, YouTube Music and Get More on the Y2.',
     'https://github.com/y1-community/repriseos-vpod', '0.5.5'),
    ('Rockbox (recommended)', 'The most feature-complete and stable Rockbox port for the Y2, running the stable iPod Classic Rockbox firmware: folders, FLAC and Ogg, plugins and themes.',
     'https://github.com/y1-community/rockbox-vpod', '4.0'),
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
            '<p><strong>Video playback.</strong> The 24 December RepriseOS preview fixes movie playback and scrubber seeking, confirmed on the Y2. Rockbox 4.0 plays MPEG-1 video with sound and hold-to-seek, confirmed on the test bench; Y2 playback is not yet measured. <a href="../progress/">What works tonight</a> has the details.</p>'
            '<p><strong>The Quick Menu works on every firmware.</strong> Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time, on any screen. Bluetooth, Wi-Fi and Audio Output settings are inside. On Rockbox, PodBox and RockPod, the Wi-Fi and Bluetooth add-ons are a work in progress; the Quick Menu still works there.</p>'
            '<p id="discord">%s Report a bug by <a href="%s">opening a new issue</a>.</p>'
            '<p>From 24 December 2026 the preview tree is frozen so people can open pull requests against a known tip. '
            '<a href="%s">Read the freeze note</a>.</p>' % (preview_table(), DISCORD, NEW_ISSUE, FREEZE))

page('days/', 'A week with it: what you would do with an iPod now', 'Seven ordinary days with the player in your pocket, and exactly which buttons to press on each of them.', 'pink',
lead('A week with&nbsp;it.', 'Seven ordinary days. The phone stays in the&nbsp;bag.',
     y2('wheel/now-0.png', 320, 240, 'Now Playing: Sugar Plum Fairy from The Nutcracker')) +
day('monday', 'yellow', 'Monday, the&nbsp;7:42.', 'One hand on the rail, the other in your pocket. You want that record with the planets on it, and you know roughly where it is, because records have covers and you have a thumb. Three stops later you notice nobody has asked you to rate anything.',
    ['Music', 'Cover Flow', 'turn', 'Select/OK'], img('wheel/c-03.png', 320, 240, 'Cover Flow with The Planets in front'), 'bleed') +
day('tuesday', 'cyan', 'Tuesday, a song from a&nbsp;café.', 'It was playing when you paid, and you caught half a line. The café has Wi-Fi. You spell what you remember with the wheel, pick the one with the right cover, and carry on with your coffee while it arrives.',
    ['Extras', 'YouTube Music', 'Search'], img('ytm.png', 320, 240, 'The YouTube Music page in RepriseOS'), 'flip') +
day('wednesday', 'night', 'Wednesday, flour on both&nbsp;hands.', 'The player sits on the shelf and the speaker by the window does the singing. You chose it once, weeks ago. Everything you own, in any order, and not one message about a parcel in the middle of the&nbsp;onions.',
    ['Settings', 'Bluetooth', 'your speaker', 'Shuffle Songs'], img('radio.png', 480, 360, 'Bluetooth and Wi-Fi in the iPod’s Settings')) +
day('thursday', 'lime', 'Thursday, the back&nbsp;seat.', 'Somebody is seven, and it is an hour to grandma’s. You can hand this over without a second thought: there is no feed in it, no shop and nobody to talk to. Just a board of gems and a wheel to turn, and that turns out to be plenty.',
    ['Get More', 'Games', 'Bejeweled'], img('game-bejeweled.png', 320, 240, 'Bejeweled on the iPod: a full board, one red gem selected'), 'rise') +
day('friday', 'orange', 'Friday, eleven hours by&nbsp;train.', 'You packed on Thursday night: the cable, two audiobooks, a pile of podcasts. The computer said it was done, the player said it was fine to pull the plug. From here on you need a window seat and no signal at all.',
    ['Plug it in', 'drag it over', 'eject', 'go'], img('y2-connected.png', 480, 360, 'The player after a sync: OK to Disconnect'), 'flip') +
day('saturday', 'violet', 'Saturday, a box in the&nbsp;attic.', 'Inside is a laptop with a cracked hinge, and on it a library that stops in 2009. You plug the player in. The old program sees an iPod, because it has only ever known iPods, and gives it everything, down to the playlist you made for somebody whose name you now say differently.',
    ['Music', 'Playlists'], img('wheel/music-2.png', 320, 240, 'Playlists in the Music menu')) +
day('sunday', 'yellow', 'Sunday, the good&nbsp;headphones.', 'Nobody needs you before noon. Today the player you set up as a Rockbox gets its turn: folders the way you sorted them, files as large as they like, an equalizer with more bands than you have opinions.',
    ['Rockbox', 'Files', 'that folder', 'play'], img('rockbox-audio.png', 480, 360, 'Rockbox playing a song'), 'rise') +
scene('night', '<h2 class="off">The two buttons to&nbsp;remember.</h2><div class="off big"><p>Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together. The Quick Menu opens over whatever is on the screen: a song, a menu, a game, even the settings. It works at any time, on any firmware: iPod classic, RepriseOS, Rockbox, PodBox and RockPod.</p><p>Bluetooth, Wi-Fi and Audio Output settings are inside. So are USB and Restart iPod. Press <strong>Menu/Back</strong> and the menu closes. Your music never stopped.</p></div>') +
'''<section class="poster" data-poster="paper"><div class="read">
<h2>I want to</h2>
<div class="scroll"><table><thead><tr><th>You’d like to</th><th>So you</th></tr></thead><tbody>
<tr><th>hear everything, in any order</th><td>choose Shuffle Songs in the first menu.</td></tr>
<tr><th>find a record by its cover</th><td>open Music, then Cover Flow, and turn.</td></tr>
<tr><th>make it louder</th><td>turn the wheel while a song plays.</td></tr>
<tr><th>jump to the good part</th><td>press Select/OK while it plays, then turn.</td></tr>
<tr><th>lose the cable</th><td>open Settings, then Bluetooth, and pick your headphones.</td></tr>
<tr><th>get online</th><td>open Settings, then Wi-Fi. Play changes the letters, Previous rubs out, Next is done.</td></tr>
<tr><th>have a song you don’t own yet</th><td>open Extras, then YouTube Music, and search.</td></tr>
<tr><th>have a new game</th><td>open Get More and choose one. It says how big it is and how long it will take.</td></tr>
<tr><th>put your own music on it</th><td>plug it into <a href="../sync/">your computer</a>, which will think it’s an iPod.</td></tr>
<tr><th>change Bluetooth, Wi-Fi or Audio Output, on any firmware</th><td>hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together, wherever you are. Choose the setting in the Quick Menu.</td></tr>
<tr><th>switch to another speaker, or restart a sulking iPod</th><td>hold Menu/Back and Select/OK together, then choose Output or Restart iPod.</td></tr>
<tr><th>stop your pocket from skipping songs</th><td>press Power briefly. Hold turns on, so the wheel, buttons and Quick Menu do nothing while the music keeps playing. Press Power again to unlock.</td></tr>
<tr><th>record your voice, or listen to FM radio</th><td>not yet, sorry. <a href="../ipod-classic/#not-yet">We’re working on both</a>.</td></tr>
</tbody></table></div>
<p>A few of these days have only happened on our test bench so far. <a href="../progress/">What works tonight</a> says which ones.</p>
</div></section>''' +
onward('pink', 'guide/', 'Before Monday, a quick start.', 'Getting started'))

page('iridium/', 'Iridium: the Linux distribution that runs vPod on the Y2', 'Iridium is the Linux distribution forked from Y2Linux that runs vPod, the iPod Classic emulator, and iPod firmware on the Innioasis Y2.', 'violet',
lead('The first thing you&nbsp;see.', 'Iridium is the Linux distribution forked from Y2Linux that runs on the Innioasis Y2. It is the stage manager: it wakes the player, runs the first-start questions, starts vPod, the iPod Classic emulator, keeps your music safe, and then has the good manners to disappear.',
     y2('iridium-dark-home.png', 480, 360, 'Iridium’s menu on the Y2')) +
scene('night', '<h2 class="left">One firmware, chosen&nbsp;once.</h2><div class="right big"><p>RepriseOS, Rockbox and iPod classic each have their own package. Pick the one you want in Innioasis Updater CE, or try its preview build, and that firmware boots straight into the player.</p><p>Iridium Full is the separate package for power users, tinkerers and developers. It adds the Linux desktop and the toolbox for people treating the Y2 as part iPod, part cyberdeck. It is not the pick for everyday listening.</p><p class="updater-actions"><a class="go" href="../get/#preview">Choose a firmware</a> <a class="go" href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview</a></p></div>') +
scene('orange', '<div class="left"><h2>The menu behind the&nbsp;menu.</h2><p class="big">The iPod’s own software has never heard of Wi-Fi. So Iridium waits in the wings. Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together, in the middle of a song, and it steps forward: headphones, a network, another speaker across the room. The same two buttons open the Quick Menu at any time, on every firmware.</p><p class="big">Press <strong>Menu/Back</strong> and it’s gone. The song never stopped.</p><p>Bluetooth, Wi-Fi and Audio Output settings are in the Quick Menu. The first line says FM Radio. That one is still being built and <a href="../ipod-classic/#not-yet">doesn’t play yet</a>.</p></div><div class="right">' + img('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu lying over a running iPod: FM Radio, USB, Wi-Fi, Bluetooth, Output, Wireless Audio, YouTube Music, Extras') + '</div>') +
scene('lime', '<div class="left5">' + img('iridium-light-general.png', 480, 360, 'Iridium’s General settings in the iPod’s light style') + '</div><div class="right7"><h2>It borrowed the iPod’s handwriting.</h2><p class="big">Same letters, same blue bar, same slide from one page to the next. The scroll bar only shows itself while your thumb is on the wheel, because that is when you need it. If you can’t tell where the iPod ends and Iridium begins, we did it right.</p></div>') +
scene('cyan', '<h2 class="left">It packs the&nbsp;bag.</h2><div class="right big"><p>Flash the player first. The flash leaves the memory card as it is. Put the card in if it is out. Then Iridium asks your name and which computer you own, lets you assign space for your iPod, and asks about Wi-Fi: Select is <strong>Choose a Network</strong>, Menu is <strong>Don\'t connect</strong>. <strong>That set-up wipes and repartitions a new card for vPod, so back up the card first.</strong> Your songs, playlists and settings live on that card. Move it to another Y2 and your iPod moves with it. To run those questions again later, open Settings, then Reset, then <strong>Set up again</strong>.</p><p>It also goes shopping. Get More is a shelf of games, little apps and additions for your iPod, with a proper page for each: what it is, who made it, how big it is.</p></div>' + strip([
  ('extras-item.png', 480, 360, 'An item’s page in Get More with its description, size and what it needs', 'Everything you want to know before you say yes.', ),
  ('extras-progress.png', 480, 360, 'A download with a progress bar in megabytes', 'It tells you how far along it is.'),
  ('extras-restart-confirm.png', 480, 360, 'A question: restart your iPod to finish?', 'And it asks before it interrupts the music.'),
  ('iridium-lock.png', 480, 360, 'Iridium Screen Lock tumbler matching the iPod classic', 'A four-number lock that follows your iPod.')])) +
onward('yellow', 'vpod/', 'So how does an iPod run on something that isn’t one?', 'With a good lie.'))

page('vpod/', 'vPod: the iPod Classic emulator for the Innioasis Y2', 'vPod is an iPod Classic emulator on the Innioasis Y2. It runs iPod firmware on top of Iridium, the Linux distribution forked from Y2Linux.', 'yellow',
lead('The good&nbsp;lie.', 'vPod is an iPod Classic emulator. The iPod’s software is loyal. It will only ever work for an iPod. So vPod became one.', y2('wheel/now-0.png', 320, 240, 'Now Playing on the iPod software running on vPod, the iPod Classic emulator')) +
scene('night', '<h2 class="left">They speak the same&nbsp;language.</h2><div class="right big"><p>Here is the lucky part. The chip inside the iPod classic and the chip inside the Y2 come from the same family. A sentence written for one makes sense to the other.</p><p>So nothing is translated. The iPod’s program runs on the Y2’s processor directly, at full speed, word for word as Apple wrote it.</p></div>') +
scene('yellow', '<div class="left"><h2>Then it reaches for something.</h2><p class="big">A program doesn’t only think. It touches things: the screen, the wheel, the disk. And the moment the iPod’s software reaches out, its hand closes on nothing, because none of those parts are here.</p><p class="big">That is where vPod stands.</p></div><dl class="talk off"><div><dt>“Draw this picture.”</dt><dd>vPod carries it to the Y2’s own screen, dot by dot.</dd></div><div><dt>“Read song number 212.”</dt><dd>It fetches the right piece of your memory card and calls it a hard disk.</dd></div><div><dt>“Send this to the headphone chip.”</dt><dd>It hands the sound to Linux, which knows where your headphones are.</dd></div><div><dt>“Somebody plugged in a cable.”</dt><dd>It lets the iPod do the talking. The computer hears an iPod because it is one.</dd></div></dl>') +
scene('pink', '<h2>Four storeys, one&nbsp;song.</h2><ul class="layers"><li data-poster="paper"><strong>The iPod</strong><span>Apple’s software, RepriseOS or Rockbox. It believes everything it is told.</span></li><li data-poster="yellow"><strong>vPod</strong><span>Plays every part of an iPod’s circuit board that isn’t the processor.</span></li><li data-poster="violet"><strong>Iridium and Linux</strong><span>Run the real screen, the real wheel, Wi-Fi, Bluetooth, the card and the battery.</span></li><li data-poster="night"><strong>The Y2</strong><span>Metal, glass and a wheel. The only thing here you can drop.</span></li></ul>') +
scene('cyan', '<div class="left"><h2>A lie has to be&nbsp;quick.</h2><p class="big">Every time the iPod reaches for a part, everything stops for a heartbeat while vPod answers. In the first weeks that heartbeat was far too long, and music crawled at a seventh of its speed.</p><p class="big">The culprit was a diary. Linux wrote down every single one of those moments, in full. We asked it to stop writing. Each answer went from 155 millionths of a second to 4, and the music came back.</p></div>') +
scene('lime', '<h2 class="off">It never takes&nbsp;sides.</h2><div class="off big"><p>vPod copies the machine and never the person using it. It stands on the shared research of <a href="https://github.com/davidmonterocrespo24/qemu-ipod-classic">qemu-ipod-classic</a>, <a href="https://github.com/spirk0/retailos-y1">retailos-y1</a>, <a href="https://github.com/xXJSONDeruloXx/fliwheel">fliwheel</a>, and <a href="https://github.com/daniel5151/clicky">clicky</a>, and has no idea whether it is talking to Apple’s software, to RepriseOS or to Rockbox. It never edits any of them to make its own life easier. If one of them asks a question an iPod would answer, vPod answers it.</p><p>When it gets an answer wrong, that’s our bug, and we go and find it. <a href="../how-it-was-built/">Some of those hunts are good stories.</a></p></div>') +
onward('cyan', 'sync/', 'It even fools your computer.', 'Plug it in.'))

page('repriseos/', 'RepriseOS on the Y2 with vPod, the iPod Classic emulator', 'RepriseOS on the Innioasis Y2: vPod, the iPod Classic emulator, runs it on Iridium, the Linux distribution forked from Y2Linux, with Wi-Fi and YouTube Music.', 'pink',
lead('The iPod, continued.', 'Apple put down the pen in 2014. A handful of people picked it up again and called the next chapter RepriseOS.', y2('wheel/c-05.png', 320, 240, 'Cover Flow in RepriseOS')) +
scene('paper', '<h2 class="left">Everything you remember, plus the things you asked&nbsp;for.</h2><div class="right big"><p>It is still the iPod. Cover Flow still flips, the clock still ticks. But there is a proper equalizer now, a queue you can add to, new looks, and a folder you can fill with music from any computer.</p><p>All of that is the work of the <a href="https://repriseos.com">RepriseOS</a> team. We only gave it a new place to live.</p><p>Two things still wait for their turn, here and on the iPod classic: <a href="../ipod-classic/#not-yet">recording your voice, and FM radio</a>.</p></div>') +
scene('night', '<h2 class="left5">Then we taught it to go&nbsp;online.</h2><p class="big right7">The Y2 has an antenna. No iPod classic ever did. So we wrote four additions that look as if they had always been there. Bluetooth, Wi-Fi and Audio Output settings are in the Quick Menu too: hold Menu/Back and Select/OK together at any time, on every firmware.</p>' + strip([
  ('wheel/more-0.png', 320, 240, 'Get More in RepriseOS', '<strong>Get More.</strong> A shelf of games, apps and additions, right inside the iPod.'),
  ('ytm.png', 320, 240, 'YouTube Music in RepriseOS', '<strong>YouTube Music.</strong> Find a song with the wheel and keep it for the train.'),
  ('radio.png', 480, 360, 'Settings in RepriseOS on the player, with Bluetooth and Wi-Fi in the list', '<strong>Wi-Fi and Bluetooth.</strong> In Settings, between Appearance and Audiobooks, where you’d look for them.')])) +
scene('paper', '<h2 class="left">Films play, and you can jump through&nbsp;them.</h2><div class="right big"><p><strong>Video playback is fixed in the 24 December preview build.</strong> H.264 movies play with sound, pause and resume, and replay from the start. While a film plays, press Select/OK to open the scrubber: turn the wheel to move the playhead, then press Select/OK to jump there. This was checked on the Y2 with the rebuilt package.</p><p>Holding Next or Previous on a film still leaves a green picture after you let go. That fix is still to come. <a href="../progress/">What works tonight</a> lists it.</p></div>' + strip([
  ('video-reprise-play.png', 480, 360, 'An Earth frame playing in the Movies player on the Y2', '<strong>Playback.</strong> Real decoded frames, with sound from the guest.'),
  ('video-reprise-scrub.png', 480, 360, 'The scrubber over a film, showing 0:00 / -0:30', '<strong>Scrubbing.</strong> Select/OK opens the scrubber; the wheel moves the playhead; Select/OK jumps.')])) +
scene('yellow', '<h2 class="left">Yes, the games.</h2><p class="big right">Somewhere in a drawer you still have a high score. The old click-wheel games run again, and next to them the new ones fans have written since: a 2048, and arcade favourites like PAC-MAN. Here is what they look like on the wheel.</p>' + strip([
  ('game-bejeweled.png', 320, 240, 'Bejeweled on the iPod: a full board, one red gem selected', 'Bejeweled.'),
  ('game-pacman.png', 320, 240, 'PAC-MAN played with the click wheel: 70 points on stage 1', 'PAC-MAN.'),
  ('game-tetris.png', 320, 240, 'Tetris on the iPod: a red piece falling over level 1', 'Tetris.'),
  ('game-spore.png', 320, 240, 'Spore Origins, level 1, played with the click wheel', 'Spore Origins.'),
  ('game-sims-bowling.png', 320, 240, 'The Sims Bowling: the power bar set for the first frame', 'The Sims Bowling.'),
  ('game-vortex.png', 320, 240, 'Vortex, built into the iPod software, level 1', 'Vortex.'),
  ('game-2048.png', 480, 360, '2048, a community game written for the iPod, with two tiles on the board', '2048, written by the community.'),
  ('game-list.png', 320, 240, 'The iPod Games menu: Bejeweled, Bounce, Doom and iPod Quiz', 'The Games menu.')])) +
scene('paper', '<div class="mid small"><p><strong>About the games.</strong> Every game name, picture and character on this page belongs to its owner. We show them for archival, fair-use purposes, to keep a record of software that would otherwise be lost. Click-wheel games come from public archival sources, and you must own a copy lawfully to play them. The Iridium and vPod developers take no responsibility for use that goes against the terms on which a game was sold.</p></div>') +
scene('pink', '<h2 class="off">We don’t touch a&nbsp;thing.</h2><p class="big off">RepriseOS on the Y2 is RepriseOS, straight from its makers. Our additions are ordinary extensions, the kind anybody can write. <a href="extensions/">Browse every extension, ours included</a>. When they release a new version, you get the new version.</p><p class="big off"><a href="../developers/">How to write one yourself</a></p>') +
updater_lander('RepriseOS', 'yellow', 'https://github.com/y1-community/repriseos-vpod', '0.5.5') +
onward('lime', 'ipod-classic/', 'Prefer it the way it was?', 'Exactly as you left it.'))

page('ipod-classic/', 'iPod classic on the Y2: Apple’s firmware through vPod', 'Apple’s iPod classic software, menus unchanged, runs on the Y2 through vPod, the iPod Classic emulator, on Iridium, the Linux distribution forked from Y2Linux.', 'lime',
lead('Exactly as you left&nbsp;it.', 'Version 2.0.5. The last one Apple made. The menus are exactly as Apple left them. It runs on the Innioasis Y2 through vPod, the iPod Classic emulator, on top of Iridium.', y2('wheel/music-0.png', 320, 240, 'The Music menu of the iPod classic software, running in vPod')) +
scene('paper', '<div class="mid big"><p>You know this one. You know that a slow thumb goes one song at a time and a fast thumb goes through the alphabet. You know the screen where you typed your name with a wheel. You know that holding Select/OK does something, though you’re not sure what.</p><p>There was a 160-gigabyte brick in your coat for years, and it never once asked you to update an app.</p></div>') +
scene('violet', '<div class="left"><h2>Nothing new.<br>That’s the feature.</h2><p class="big">No additions, no accounts, no network. Playlists, Genius, Notes, a stopwatch, and a combination lock for your diary. If you want to know what the rest of this project is measured against, it is this.</p></div><div class="right">' + img('classic-lock.png', 320, 240, 'The combination lock screen of the iPod') + '</div>') +
scene('cyan" id="not-yet', '<h2 class="left">Two things it can’t do&nbsp;yet.</h2><div class="right big"><p><strong>Hear you.</strong> Voice Memos is in the menu and the Y2 has a microphone, but the two haven’t met. Recording doesn’t work yet.</p><p><strong>Play the radio.</strong> The Y2 has an FM radio. No iPod classic ever had one. Apple sold it separately: a little remote control on the headphone cable, with the radio inside. Plug it in, and the iPod grew a Radio page.</p><p>That is our way in, and it’s a long one. We want to find out exactly what Apple’s iPod Radio Remote and the iPod say to each other. Then the Y2 can answer in its place, and the iPod’s own Radio page will tune the Y2.</p></div>') +
scene('night', '<h2 class="left">And when you miss the&nbsp;future?</h2><p class="big right">Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together, on any screen. The Quick Menu opens over Apple’s software with Wi-Fi, Bluetooth and the speaker in the kitchen, and Apple’s software never finds out. The same two buttons work at any time, on every firmware.</p>') +
updater_lander('iPod classic', 'violet', 'https://github.com/y1-community/ipod-classic-vpod', '2.0.5') +
onward('orange', 'rockbox/', 'There’s always one who won’t do as told.', 'The rebel.'))

page('rockbox/', 'Rockbox on the Y2 with vPod, the iPod Classic emulator', 'Rockbox, the open iPod firmware, runs on the Innioasis Y2 through vPod, the iPod Classic emulator, on Iridium, the Linux distribution forked from Y2Linux.', 'orange',
lead('The rebel.', 'Rockbox has been throwing out the software on music players since 2001. It wasn’t going to skip this one. This is the most feature-complete and stable Rockbox port for the Y2, because it runs the stable iPod Classic Rockbox firmware itself.', y2('rockbox-audio.png', 320, 240, 'A song playing in Rockbox')) +
scene('night', '<h2 class="left">It plays what you&nbsp;have.</h2><div class="right big"><p>FLAC, Ogg, that one strange file from 2004. No library to build, no computer to ask. Drop a folder on the card and press play.</p><p>Then change the way it looks, the way it sounds, the way it scrolls. Rockbox has a setting for everything, and a setting for how you’d like to see the settings.</p></div>') +
scene('orange', '<div class="left5">' + img('rockbox-plugins.png', 1024, 620, 'Six Rockbox screens in two themes with our add-ons for Wi-Fi, Bluetooth and YouTube Music') + '</div><div class="right7"><h2>It keeps its own&nbsp;style.</h2><p class="big">We added Wi-Fi, Bluetooth and YouTube Music here too. They wear whatever theme you picked, because telling Rockbox what to wear has never worked for anyone.</p><p class="big"><strong>The Bluetooth and Wi-Fi add-ons are a work in progress.</strong> They are preview versions. They can change, and not every Rockbox build carries every part yet.</p><p class="big"><strong>The Quick Menu always works.</strong> Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time, on any firmware, and Bluetooth, Wi-Fi and Audio Output settings are there.</p></div>') +
scene('paper', '<h2 class="left">Films play here&nbsp;too.</h2><div class="right big"><p>Rockbox’s MPEG player plays MPEG-1 (320 by 240) video with picture and sound. Hold Previous to rewind and Next to fast-forward, then let go to carry on. The player’s own on-screen display shows the time and volume.</p><p><strong>Test bench so far.</strong> This passed on our test bench with Rockbox 4.0. It has not been measured on the Y2 yet, and software decoding is slow on the bench. <a href="../progress/">What works tonight</a> says when that changes.</p></div>' + strip([
  ('video-rockbox-play.png', 320, 240, 'A decoded Earth frame in Rockbox’s MPEG player, with time and volume', '<strong>Playback.</strong> Picture and sound from Rockbox’s own MPEG player.'),
  ('video-rockbox-seek.png', 1280, 480, 'Eight frames across rewind, release and fast-forward in Rockbox', '<strong>Seeking.</strong> Hold Previous or Next to rewind or fast-forward; let go to carry on.')])) +
scene('yellow', '<h2 class="off">A few things to&nbsp;know.</h2><div class="off big"><p>Rockbox can’t read a card laid out for a Mac. Card setup always makes a Windows-format (FAT32) card, which works with Macs too.</p><p>And it shares the songs with the iPod. Same card, same folder, two very different opinions about how to play them.</p><p>FM radio and voice recording <a href="../ipod-classic/#not-yet">don’t work yet</a>, not even for a rebel.</p><p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> For Bluetooth, Wi-Fi and Audio Output settings at any time, hold Menu/Back and Select/OK together to open the Quick Menu. It works on every firmware, including Rockbox, PodBox and RockPod.</p><p>Rockbox runs on our test bench with sound. Its first real run on the player itself is still ahead of us, and <a href="../progress/">we’ll say so when it has happened</a>.</p><p>After Rockbox is on the player, read <a href="../guide/rockbox/">Getting started with Rockbox</a>.</p></div>') +
updater_lander('Rockbox', 'cyan', 'https://github.com/y1-community/rockbox-vpod', '4.0') +
onward('cyan', 'lxde/', 'One more. You won’t believe this one.', 'A desktop in your pocket.'))

page('lxde/', 'Iridium Full: a Linux desktop on the Y2', 'The Linux desktop is part of Iridium Full, a separate firmware for the Innioasis Y2 for power users, tinkerers and developers. For daily listening, choose RepriseOS or Rockbox instead.', 'cyan',
lead('A desktop in your&nbsp;pocket.', 'The Linux desktop comes with <strong>Iridium Full</strong>, a separate firmware for the Innioasis Y2. It is for power users, tinkerers and developers who want the Y2 to be part iPod, part cyberdeck. If you want a music player for every day, install RepriseOS or Rockbox instead: they boot straight into the player and leave the desktop out of your way.', y2('desktop.png', 480, 360, 'The desktop at the player’s own size: Music, iPod drive, Terminal, Web, Firefox, Y2 Settings')) +
scene('night', '<h2 class="left">The ring moves the&nbsp;pointer.</h2><div class="right big"><p>The ring around the wheel is four buttons: Menu moves the pointer up, Play moves it down, and Previous and Next move it left and right. Hold a button and the pointer speeds up.</p><p>The touch wheel scrolls. A fast turn scrolls three steps at a time. Press Select/OK to click. To drag, hold Select/OK and move with the ring buttons.</p><p>The desktop runs at the screen’s own 480 by 360, so text stays sharp. It is slower than your laptop and far more likely to make somebody on the bus ask what that is.</p></div>') +
scene('orange', '<h2 class="left">The keyboard comes up when you ask&nbsp;it.</h2><div class="right big"><p>Hold Select/OK still for a moment. A small menu opens by the pointer: Secondary click, Type here, Voice input and Leave desktop. Turn the wheel to Type here and press Select/OK.</p><p>A glossy black keyboard slides up from the bottom of the screen, like the tray in the iPod’s Search page. The wheel moves the blue key, Select/OK types it, Previous deletes, Next types a space, and Play changes the set: small letters, capitals, numbers, symbols, then keys such as Enter, Tab and the arrows. Menu puts it away.</p><p>To leave the desktop, hold Menu and Play together for two seconds, or choose Leave desktop.</p></div>') +
scene('lime', '<h2 class="left">It can fill its own&nbsp;iPod.</h2><p class="big right">Inside is Rhythmbox, a music program that knows iPods. The iPod it finds is the one it is running on. Drag a song across, close the desktop, and there it is in the menu.</p>' + strip([
  ('desktop-terminal.png', 480, 360, 'A terminal window showing the December calendar', 'A real terminal, for real terminal people.'),
  ('desktop-files.png', 480, 360, 'The file manager showing the home folder', 'Your files, in a window, on a thing with a headphone jack.')])) +
scene('violet', '<h2 class="off">Or borrow a bigger&nbsp;screen.</h2><p class="big off">On the same Wi-Fi, your computer can open the player’s desktop in a window and use it with a real keyboard. When you’re done, hold Menu and Play for two seconds and the desktop closes. Back on the player, you are at the Iridium menu again.</p>') +
scene('paper', '<h2 class="left" id="get-it">How to get Iridium&nbsp;Full.</h2><div class="right big"><p><strong>Install the Iridium Full firmware.</strong> It is its own package, with the Linux desktop and the developer toolbox included. The preview build is on GitHub now. RepriseOS and Rockbox preview releases are available in Innioasis Updater CE; other firmwares will land in Updater CE later.</p><p><strong>Just want an iPod in your pocket?</strong> Choose RepriseOS or Rockbox in Innioasis Updater CE. They are the recommended picks for everyday listening, and they boot straight into the player with no desktop to look after.</p><p class="updater-actions"><a class="go" href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview 0.9.0</a> <a class="go" href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> <a class="go" href="https://github.com/y1-community/rockbox-vpod/releases/tag/4.0">Rockbox preview</a> <a class="go" href="../get/#updater">Install steps</a></p><p class="small">Iridium Full is best suited to power users, tinkerers and developers. For everyday listening, choose RepriseOS or Rockbox.</p></div>') +
onward('yellow', 'guide/', 'Enough looking. Time to hold one.', 'Getting started with it.'))

page('examples/', 'Everyday examples: what to press for the small things', 'Concrete ways to use the player in ordinary life: the train, the kitchen, a friend’s question, a card from a Mac, and a set-up that needs doing again.', 'orange',
lead('Small things, done&nbsp;well.', 'Not a tour of features. A pile of ordinary moments, and what to do in each one.', y2('wheel/cf-open.png', 320, 240, 'The Entertainer open from Cover Flow')) +
'''<section class="poster" data-poster="paper"><div class="read">
<h2>Pick your moment</h2>
<div class="scroll"><table><thead><tr><th>If this is you</th><th>Start here</th></tr></thead><tbody>
<tr><th>On the train, one hand on the rail</th><td><a href="#train">Shuffle Songs, then put it away</a></td></tr>
<tr><th>Cooking, with flour on both hands</th><td><a href="#kitchen">The speaker by the window</a></td></tr>
<tr><th>Somebody asks what it is</th><td><a href="#guest">The hidden Quick Menu</a></td></tr>
<tr><th>You want Bluetooth, Wi-Fi or Audio Output on any firmware</th><td><a href="#quick">Hold Menu/Back and Select/OK together</a></td></tr>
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
<p>Some of these have only happened on our test bench so far. <a href="../progress/">What works tonight</a> says which, plainly.</p>
</div></section>''' +
day('train', 'yellow', 'The 7:42, one hand on the&nbsp;rail.', 'You don’t want to choose. You want the player to choose. Turn to Shuffle Songs in the first menu, press Select/OK, and put it in your coat. Press Power once to turn Hold on, so the bag strap can’t skip a song. Press Power again to unlock it.',
    ['Music', 'Shuffle Songs', 'Select/OK', 'Power: Hold on'], img('wheel/now-0.png', 320, 240, 'Now Playing: Sugar Plum Fairy from The Nutcracker'), 'bleed') +
day('kitchen', 'cyan', 'Something on, both hands in the&nbsp;flour.', 'The speaker in the kitchen has been paired since the week you bought it. Hold Menu/Back and Select/OK together, choose Output, pick the speaker and let the screen fade. Menu/Back closes the door behind you.',
    ['Menu/Back + Select/OK', 'Output', 'your speaker', 'Menu/Back'], img('radio.png', 480, 360, 'Bluetooth and Wi-Fi in the iPod’s Settings'), 'flip') +
day('guest', 'violet', 'Somebody picks it up and asks what it&nbsp;is.', 'No account, no feed and no shop to explain. Hand it over on Now Playing and let them turn the wheel. If they want to see more, hold Menu/Back and Select/OK together. That opens the Quick Menu, the hidden door. It works at any time, on any firmware, with USB, Wi-Fi, Bluetooth, Output and Extras inside. FM Radio is listed there too, but it doesn’t play yet.',
    ['Menu/Back + Select/OK', 'Extras', 'turn', 'Menu/Back'], img('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu lying over a running iPod'), 'rise') +
day('cover', 'night', 'You remember the sleeve, not the&nbsp;title.', 'It was green, or maybe blue, and there was a planet on it. Open Music, choose Cover Flow, and turn the wheel until the right sleeve faces you. Press Select/OK to open the tracks and play the one you came for.',
    ['Music', 'Cover Flow', 'turn', 'Select/OK'], img('wheel/c-03.png', 320, 240, 'Cover Flow with The Planets in front'), 'bleed') +
day('computer', 'lime', 'The album you ripped at the&nbsp;weekend.', 'Plug in the cable. Your computer calls it an iPod, because that is what it has always known. Open Finder on a Mac, or iTunes on Windows, tick the album and press Apply. When the player says it is safe, eject and unplug.',
    ['Plug in', 'Finder or iTunes', 'Sync', 'Eject'], img('y2-connected.png', 480, 360, 'The player after a sync: OK to Disconnect'), 'flip') +
'''<article class="read">
<h2 id="quick">Bluetooth, Wi-Fi and Audio Output, on any firmware</h2>
<p><strong>Hold Menu/Back and Select/OK together.</strong> Do it at any time, on any screen, on any firmware: iPod classic, RepriseOS, Rockbox, PodBox or RockPod. The Quick Menu opens over what you were doing. Turn the wheel to Bluetooth, Wi-Fi or Audio Output, then press Select/OK to open its settings. Press Menu/Back to close the menu and go back. Your music keeps playing.</p>
<p>On Rockbox, PodBox and RockPod, the Bluetooth and Wi-Fi add-ons are a work in progress. The Quick Menu uses the same two buttons there, so settings stay within reach even when an add-on is missing or unfinished. <a href="../guide/rockbox/">Getting started with Rockbox</a> explains more.</p>
<h2 id="offline">What works without Wi-Fi</h2>
<p>Almost everything that makes it a music player. Songs, playlists, Cover Flow, Shuffle Songs, Bluetooth and Rockbox all come from the card in your hand. Wi-Fi is only for the extra shelves and for fetching new music: additions from Extras, a song from YouTube Music. On a long ride through no bars, the player does not even ask.</p>
<h2 id="find">A song you only heard&nbsp;once</h2>
<p>Open Extras, then YouTube Music. The first time, it gives you a short code to type into the page it names on your phone or computer. Then search for what you remember, choose the one with the right cover, and watch the download bar. On the test bench it joins the rest of your library, so Shuffle Songs finds it later. That last step is still being finished on the player.</p>
<p>The last step has been checked furthest on our test bench. <a href="../progress/">What works tonight</a> says where it has reached on the player.</p>
<p>Rockbox, PodBox and RockPod have <a href="../guide/rockbox/">their own getting started guide</a>, because they play folders rather than an iTunes library.</p>
<h2 id="card">The card that came out of a&nbsp;Mac</h2>
<p>Card setup, resets and erases make a Windows-format (FAT32) card. It is at home almost everywhere, including Macs, and it is the only kind Rockbox can read. A Mac card (HFS+) is an experimental option for developers only, under Iridium’s Settings, Developer.</p>
<p>Already set up as a Mac card? Open Settings, Reset, Set up again to make it FAT32. That erases the iPod’s part of the card, so you fill it again afterwards. Everything else on the card stays where it is.</p>
<h2 id="rockbox">Rockbox, PodBox and RockPod</h2>
<p>Apple’s iPod software follows the iPod’s rules, and RepriseOS builds on the same habits. Rockbox follows yours: folders as deep as you like, FLAC and Ogg, an equalizer with more bands than most people have opinions. PodBox and RockPod are two Rockbox forks made for the iPod classic by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a> and <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a>.</p>
<p>Each firmware has its own first-install package: iPod classic, RepriseOS, Rockbox, PodBox and RockPod. A package boots straight into the firmware it carries. Choose the one you want to listen with. Rockbox has played with sound on our test bench; its first real run on the player itself is still ahead of us, and <a href="../progress/">What works tonight</a> says when that changes.</p>
<h2 id="stuck">When it stops&nbsp;answering</h2>
<ol class="steps">
<li><strong>Restart the iPod.</strong> Hold Menu/Back and Select/OK together, choose Restart iPod, and let it come back. Your music isn’t touched.</li>
<li><strong>Wake the computer connection.</strong> If the computer doesn’t see the player, open the Quick Menu with Menu/Back and Select/OK together, choose USB, then Connect now. Try another cable too; many cables only carry power and keep quiet about the rest.</li>
<li><strong>Still nothing?</strong> Hold Power for about 10 seconds to restart the Y2. Then press Power again to start it. Nothing on the card is changed.</li>
</ol>
<h2 id="hold">Hold and the power&nbsp;button</h2>
<p>The Y2 does not have a separate Hold switch. A short press of <strong>Power</strong> does that job. On a lit screen, one short press turns Hold on or off. While Hold is on, the wheel, the buttons and the Quick Menu are ignored. The music keeps playing. Press Power again to unlock the controls.</p>
<p>On a dark screen, a short press of Power only wakes the screen. It does not change Hold. If Hold was on, press Power once to wake the screen and again to unlock the controls. The screen still goes dark by itself after the player’s normal idle timeout, so Power is not a sleep button.</p>
<p>Hold Power for about 10 seconds to restart the Y2 if it stops answering. Then press Power again to start it.</p>
<h2 id="again">Begin again, with or without the&nbsp;music</h2>
<p>Open Iridium’s Settings, then Reset. <strong>Set up again</strong> runs the questions from the first start, including Wi-Fi with <strong>Choose a Network</strong> or <strong>Don't connect</strong>, and keeps the card, your music and your saved Wi-Fi. <strong>Erase microSD Card</strong> starts with a clean card, asks you to confirm, and means it. The name you chose lives on the card, so a new card starts by asking for it.</p>
<h2>A few more, quickly</h2>
<div class="scroll"><table><thead><tr><th>When you want to</th><th>Do this</th></tr></thead><tbody>
<tr><th>change Bluetooth, Wi-Fi or Audio Output on any firmware</th><td>Hold Menu/Back and Select/OK together. Pick Bluetooth, Wi-Fi or Audio Output, then press Select/OK. Menu/Back closes the menu.</td></tr>
<tr><th>stop your pocket skipping songs</th><td>Press Power briefly to turn Hold on. The wheel, buttons and Quick Menu stop responding, but the music keeps playing. Press Power again to unlock.</td></tr>
<tr><th>unlock the controls or wake a dark screen</th><td>Press Power once to wake a dark screen. If Hold was on, press Power again to unlock the controls.</td></tr>
<tr><th>restart a player that will not answer</th><td>Hold Power for about 10 seconds. Press Power again to start it.</td></tr>
<tr><th>make it louder</th><td>Turn the wheel while a song plays.</td></tr>
<tr><th>jump to the good part</th><td>Press Select/OK while it plays, then turn the wheel.</td></tr>
<tr><th>move your music to another Y2</th><td>Move the card. Your songs, playlists, settings and name go with it.</td></tr>
<tr><th>choose the firmware you want to live with</th><td>Install RepriseOS, Rockbox, PodBox, RockPod, iPod classic or Iridium Full as its own package. RepriseOS and Rockbox are the recommended daily picks.</td></tr>
<tr><th>record your voice or listen to FM radio</th><td>Not yet. <a href="../ipod-classic/#not-yet">Here is why, and what we have in mind</a>.</td></tr>
</tbody></table></div>
<p>Want the story rather than the recipe? <a href="../days/">A week with it</a> has seven ordinary days; <a href="../guide/">Getting started</a> starts from an empty card.</p>
</article>''' +
onward('cyan', 'guide/', 'None of this is any use on an empty card.', 'Getting started'))

page('guide/', 'Getting started with Iridium and vPod', 'From a bare player and an empty memory card to your own music in your ears: how the first start goes on the Y2 with RepriseOS or iPod classic.', 'yellow',
lead('Getting started with&nbsp;it.', 'A player, an empty memory card, a cable and about an hour. Put the kettle on.', y2('classic-language.png', 640, 480, 'The iPod’s Welcome screen with a list of languages')) +
'''<article class="read">
<div class="aside"><p><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub, and more firmwares will land in Updater CE later. Discord: <a href="https://discord.gg/zHrT2zrcek">Innioasis / Timmkoo mod community</a>. The repository and its release notes say what has been tested and what has not. This is how it goes.</p><p><strong>Have your music and files off the microSD card first.</strong> Flash the player first. The flash leaves the card as it is. Put the card in if it is out, then follow the questions. A new card is wiped and repartitioned for vPod on that first start, so your iPod can have its own partition.</p><p>This guide is for RepriseOS and iPod classic. Rockbox, PodBox and RockPod follow <a href="rockbox/">their own getting started guide</a>. The Quick Menu works the same on every firmware: hold Menu/Back and Select/OK together at any time for Bluetooth, Wi-Fi and Audio Output settings.</p></div>
<h2>Flash, then put the card in</h2>
<p>Install the package, wait until the player starts, then put the microSD card in if it is not already there. With no card, the player asks for one. A card you have used before starts as you left it. A new one is set up first.</p>
<h2>It asks your name</h2>
<p>The Y2 wakes up and introduces itself. You tell it your name, then your iPod’s name, turning the wheel through the letters. Take your time over the second one. You’ll see it every day. Play changes the set of letters, Previous rubs one out, and Next means done.</p>
<h2>It prepares the card</h2>
<p>There is no format question. The card is laid out as FAT32 (Windows format), which works with Windows, Linux and Mac. It asks whether it may wipe and repartition the card for vPod. The card is split in two: one partition belongs to your iPod, and the other is ordinary storage for the Y2. You choose how much space the iPod gets. If the card already holds a vPod, it won’t ask. It recognises an old friend and leaves everything where it is.</p>
<p>HFS+ is an experimental option for developers only, under Iridium’s Settings, Developer.</p>
<h2>Wi-Fi can wait</h2>
<p>Iridium asks about Wi-Fi. Select is <strong>Choose a Network</strong>. Menu is <strong>Don't connect</strong>. You can keep the version already on this Y2 and go on without a network.</p>
<p>If you join, pick your network and type the password with the wheel. Play changes between small letters, capitals, numbers and symbols. Previous rubs out. Next means “done”.</p>
<p>If the player is online it may offer a newer copy of the iPod software. Select is <strong>Install</strong>. Menu is <strong>Use this version</strong>. If a download fails, Select is <strong>Try Again</strong>. Menu is still <strong>Use this version</strong>.</p>
<h2>It becomes an iPod</h2>
<p>The apple appears, a menu, a silence that wants filling. Setup starts the prepared firmware straight away, so you can <a href="../sync/">plug it into your computer</a> now. The running iPod handles the USB cable. If you chose Alternative USB mode, the iPod stops and Linux handles the sync.</p>
<h2>You find the hidden door</h2>
<p><strong>Hold Menu/Back and Select/OK together.</strong> Do it on any screen, even in the middle of a song. That is the Quick Menu. It works at any time and on every firmware: iPod classic, RepriseOS, Rockbox, PodBox and RockPod. If you remember one thing from this first start, remember these two buttons.</p>
<p>Bluetooth, Wi-Fi and Audio Output settings are in the Quick Menu, so you can join a network, connect headphones or pick a speaker without leaving what you were doing. Press Menu/Back to close it. The song never stopped.</p>
</article>''' +
scene('lime', '<h2 class="left">The screens you will&nbsp;see.</h2>' + strip([
  ('classic-language.png', 640, 480, 'The iPod’s Welcome screen with a list of languages', 'Welcome. Choose a language, then let the questions walk you through the rest.'),
  ('onboard-card.png', 480, 360, 'The new card question in vPod', 'A new card is set up for you. The player asks before it erases anything.'),
  ('onboard-space.png', 480, 360, 'The Y2 asking how much space the iPod gets', 'Turn the wheel to give the iPod its share of the card. The rest stays as ordinary storage for the Y2.'),
  ('onboard-erase.png', 480, 360, 'The final card setup question on the Y2', 'Nothing is erased until you choose Erase and Restart.'),
  ('wheel/main-0.png', 320, 240, 'The iPod main menu after setup, Music selected', 'Once setup finishes, the firmware opens on its own menu.'),
  ('y2-connected.png', 480, 360, 'The Y2 after syncing with a Mac: OK to Disconnect', 'Plug in after setup and your computer sees an iPod.')])) +
scene('orange', '<div class="left"><h2>Behind the&nbsp;door.</h2><p class="big">Hold Menu/Back and Select/OK together and the Quick Menu opens over whatever is running: Bluetooth, Wi-Fi, Audio Output, or a restart when the iPod sulks. It works on every firmware. Press Menu/Back and it closes again.</p><p>You’ll see FM Radio in the list. It doesn’t play yet, and Voice Memos can’t record yet. <a href="../ipod-classic/#not-yet">Here is why</a>.</p></div><div class="right">' + img('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu') + '</div>') +
'''<article class="read">
<h2>A little later</h2>
<h3>Get More</h3>
<p>In RepriseOS, open Extras and then Get More. In Iridium, open Get More. It’s the same shelf from two sides: games, small apps, additions. Read the page, press Select/OK, watch the bar fill. If the iPod has to restart to finish, it asks you first.</p>
<h3>A song you don’t own yet</h3>
<p>YouTube Music is on that same menu. The first time, it shows you a short code. Type it into the page it names, on your phone or computer, and you’re signed in everywhere on the player. Search, choose, download. The song goes into your library with the others.</p>
<h3>A lock</h3>
<p>Extras, then Screen Lock, and choose four numbers. Iridium asks for the same four, so nobody walks around the lock by leaving the iPod. If you forget them, the only way back is to install the player again. We mean that kindly.</p>
<h2>Which button does what</h2>
<div class="scroll"><table><thead><tr><th>You do this</th><th>And this happens</th></tr></thead><tbody>
<tr><th>Turn the wheel</th><td>Up and down the list. Faster thumb, bigger steps.</td></tr>
<tr><th>Select/OK</th><td>Open it, or say yes.</td></tr>
<tr><th>Menu</th><td>One step back.</td></tr>
<tr><th>Hold Menu/Back and Select/OK together</th><td>The Quick Menu opens, over anything and on every firmware. It has Bluetooth, Wi-Fi, Audio Output, USB and Restart iPod.</td></tr>
<tr><th>Power, briefly on a lit screen</th><td>Turns Hold on or off. Hold on ignores the wheel, buttons and Quick Menu, so your pocket can’t skip songs. The music keeps playing. Press Power again to unlock.</td></tr>
<tr><th>Power, briefly on a dark screen</th><td>Wakes the screen only. It does not change Hold. If Hold was on, press Power again to unlock the controls.</td></tr>
<tr><th>Power, held for about 10 seconds</th><td>Restarts the Y2 if it stops answering. Press Power again to start it.</td></tr>
<tr><th>Previous, Next and Play together</th><td>Switches the picture between small and sharp, and large.</td></tr>
</tbody></table></div>
<h2 id="hold">Hold and the power button</h2>
<p>The Y2 does not have a separate Hold switch. A short press of <strong>Power</strong> does that job. On a lit screen, one short press turns Hold on or off. While Hold is on, the wheel, the buttons and the Quick Menu are ignored. The music keeps playing. Press Power again to unlock the controls.</p>
<p>On a dark screen, a short press of Power only wakes the screen. It does not change Hold. If Hold was on, press Power once to wake the screen and again to unlock the controls. The screen still goes dark by itself after the player’s normal idle timeout, so Power is not a sleep button.</p>
<p>Hold Power for about 10 seconds to restart the Y2 if it stops answering. Then press Power again to start it.</p>
<h2>When something goes wrong</h2>
<p><strong>The iPod stopped answering.</strong> Hold Menu/Back and Select/OK together, then choose Restart iPod. Your music isn’t touched.</p>
<p><strong>The computer doesn’t see it.</strong> Open the Quick Menu with Menu/Back and Select/OK together, choose USB, then Connect now. Then try another cable. Many cables only carry power and keep quiet about it.</p>
<p><strong>You’d like to begin again.</strong> Iridium’s Settings, Reset. <strong>Set up again</strong> runs the first-start questions and keeps your music. <strong>Erase microSD Card</strong> does not, and it will make sure you meant it.</p>
<h2>The same on every firmware</h2>
<p>Some things are the same whichever firmware you chose. On iPod classic, RepriseOS, Rockbox, PodBox and RockPod, hold Menu/Back and Select/OK together at any time to open the Quick Menu. Bluetooth, Wi-Fi and Audio Output settings are always in that menu. The first-start questions about your name, the card and Wi-Fi are the same too. <a href="../guide/rockbox/">Getting started with Rockbox</a> covers what is different: copying music as folders, adding themes, and the Rockbox add-ons.</p>
</article>''' +
onward('cyan', 'sync/', 'Silence is nice. Music is nicer.', 'Plug it in.'))

page('guide/rockbox/', 'Getting started with Rockbox on the Y2', 'After Rockbox is installed: set up the card for Windows or Linux, put songs on as files, and play them from the folders you already keep.', 'orange',
lead('Getting started with&nbsp;Rockbox.', 'Same player, same card questions, then a different way of listening. This is the stable iPod Classic Rockbox build, the most feature-complete and stable Rockbox port for the Y2. Folders, files, and the wheel.', y2('rockbox-audio.png', 320, 240, 'A song playing in Rockbox', '../../assets/')) +
'''<article class="read">
<div class="aside"><p><strong>Have your music and files off the microSD card first.</strong> Flash Rockbox first. The flash leaves the card as it is. Put the card in if it is out, then follow the questions. A new card is wiped and repartitioned as FAT32 for vPod on that first start, which Rockbox reads.</p><p><strong>Remember two buttons.</strong> Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time to open the Quick Menu for Bluetooth, Wi-Fi and Audio Output settings. It works on every firmware.</p></div>
<h2>Flash, then put the card in</h2>
<p>Install the package, wait until the player starts, then put the microSD card in if it is not already there. With no card, the player asks for one.</p>
<h2>It asks your name</h2>
<p>The Y2 wakes up and asks who you are, then what to call the player. Turn the wheel through the letters. Play changes the set. Previous rubs out. Next means done.</p>
<h2>The card is prepared</h2>
<p>Setup lays the card out as FAT32 (Windows format) automatically, so Rockbox can see your files. It asks whether it may wipe and repartition the card for vPod. If the card already holds a vPod, it keeps what is there.</p>
<h2>Wi-Fi can wait</h2>
<p>Select is <strong>Choose a Network</strong>. Menu is <strong>Don't connect</strong>. If you join, pick the network and type the password with the wheel. Play cycles small letters, capitals, numbers and symbols. Previous deletes. Next finishes. If the player is online it may offer newer Rockbox. Select is <strong>Install</strong>. Menu is <strong>Use this version</strong>. If a download fails, Select is <strong>Try Again</strong>. Menu is still <strong>Use this version</strong>.</p>
<h2>Rockbox opens</h2>
<p>The apple is gone. You get Rockbox’s own menu. Open Files, walk to a folder, press Select/OK, and a song starts. There is no iTunes library to wait for.</p>
<h2>Put music on it, with no iTunes</h2>
<p><strong>Rockbox treats the Y2 like a USB drive.</strong> Plug the player into your computer with the cable. It appears in Finder on a Mac, File Explorer on Windows, or your file manager on Linux, the same way a USB stick or any other MP3 player does. There is no library to import and no iTunes to install.</p>
<p>Open the drive and copy your music folders onto it. Sort them the way you like: by artist, by album, or in one big folder. When the copy finishes, eject the drive on your computer and unplug the cable. In Rockbox, open Files, walk to your folder and press Select/OK to play a song.</p>
<p>If you use the iPod software instead, <a href="../../sync/">the music page</a> covers Finder, iTunes and Apple Devices.</p>
<h2>Make it yours with a theme</h2>
<p>Rockbox themes for iPod classic are at <a href="https://themes.rockbox.org/index.php?target=ipod6g">themes.rockbox.org</a>. Pick one and download its zip file.</p>
<p><strong>How to install a theme.</strong> Unzip the theme. Inside is a folder called <code>.rockbox</code>. Copy everything inside that folder into the <code>.rockbox</code> folder on the player drive. If the computer asks about files with the same name, replace them. Eject the drive. On the player, open Settings, then Theme Settings, and pick your new theme.</p>
<p><strong>On a Mac:</strong> Finder hides folders that start with a dot. Press <strong>Command + Shift + .</strong> (the full stop key) in Finder to show hidden files and folders. Press the same keys again to hide them.</p>
<p><strong>On Linux:</strong> The <code>.rockbox</code> folder is hidden. Turn on hidden files in your file manager first: choose <strong>Show Hidden Files</strong> from the View menu, or press <strong>Ctrl + H</strong> in most file managers.</p>
<h2>Bluetooth, Wi-Fi and Audio Output are in the Quick Menu</h2>
<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> The Rockbox add-ons for Wi-Fi, Bluetooth and YouTube Music are preview versions. They may change, and not every Rockbox build carries every part yet. When they are present, open Plugins, then Applications. They wear whatever theme you chose.</p>
<p><strong>The Quick Menu always works.</strong> Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time, on any screen, on any firmware: iPod classic, RepriseOS, Rockbox, PodBox or RockPod. Bluetooth, Wi-Fi and Audio Output settings are always in that menu. Turn the wheel to one, press Select/OK to open it, then press Menu/Back to close the menu and go back to your music.</p>
<h2>If you miss the iPod</h2>
<p>Rockbox stays Rockbox. If you want the iPod software, install the RepriseOS or iPod classic package instead; each firmware is its own install. Menu still goes back, and a long press of Power still restarts a silent player.</p>
<h2>Hold and the power button</h2>
<p>The Y2 has no separate Hold switch. A short press of <strong>Power</strong> turns Hold on or off on a lit screen. While Hold is on, the wheel, buttons and Quick Menu are ignored, but music keeps playing. Press Power again to unlock. On a dark screen, Power only wakes the screen; if Hold was on, press it again to unlock. Hold Power for about 10 seconds to restart the Y2.</p>
<h2>When something sticks</h2>
<p>To restart, hold Menu/Back and Select/OK together and choose Restart iPod. Or hold Power for about 10 seconds, then press Power again to start it. Iridium’s Settings, then Reset: <strong>Set up again</strong> keeps your songs, and <strong>Erase microSD Card</strong> starts clean if you meant to.</p>
</article>''' +
scene('yellow', '<h2 class="left">Once it is&nbsp;running.</h2>' + strip([
  ('rockbox-audio.png', 320, 240, 'A song playing in Rockbox after setup', 'After the questions, Rockbox opens on its own menu. Open Files, pick a folder and press Select/OK.'),
  ('rockbox-files.png', 480, 360, 'The Files browser in Rockbox', 'Your music is in the folders you copied over. Open a folder, choose a track and press Select/OK.'),
  ('rockbox-plugins.png', 1024, 620, 'Six Rockbox screens in two themes with our add-ons for Wi-Fi, Bluetooth and YouTube Music', 'Themes and plugins come from Rockbox, not from Apple’s Settings list.')], '../../assets/')) +
onward('cyan', '../../sync/', 'Files on a disk. Songs in your ears.', 'Copy a folder over.'))

page('guide/podbox/', 'Getting started with PodBox on the Y2', 'After PodBox is installed: the same card and Wi-Fi questions as Rockbox, then PodBox’s own menus and folders.', 'yellow',
lead('Getting started with&nbsp;PodBox.', 'PodBox is a Rockbox fork. The first hour is Rockbox’s hour, with PodBox’s own look once it opens.', y2('rockbox-audio.png', 320, 240, 'A Rockbox-family player showing a song', '../../assets/')) +
'''<article class="read">
<div class="aside"><p><strong>Have your music and files off the microSD card first.</strong> Flash PodBox first. The flash leaves the card as it is. Put the card in if it is out, then follow the questions. A new card is wiped and repartitioned as FAT32 for vPod on that first start, which PodBox reads.</p><p>PodBox is made by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a>.</p></div>
<h2>Name, card, Wi-Fi</h2>
<p>Iridium asks your name, then whether it may prepare the card as FAT32. After that, Select is <strong>Choose a Network</strong> and Menu is <strong>Don't connect</strong>. If you join, Play, Previous and Next work as on every other first start: change the letters, rub out, done. If it offers newer software, Select is <strong>Install</strong> and Menu is <strong>Use this version</strong>. A failed download offers <strong>Try Again</strong> or <strong>Use this version</strong>.</p>
<h2>PodBox opens</h2>
<p>You land in PodBox, not in Apple’s menus. Open Files, find a folder, play a song. The menus follow PodBox, so a setting you know from stock Rockbox may sit under a different heading.</p>
<h2>Put music on it</h2>
<p>Copy folders onto the iPod drive from your computer, eject, and play from Files. There is no need to build an iTunes library for this firmware.</p>
<h2>The Y2 extras and the Quick Menu</h2>
<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> On Rockbox builds that can load them, they are preview versions and may change. PodBox 26.12.19 has no Rockbox plugin loader, so it cannot load Rockbox plugins or our .rock add-ons at all.</p>
<p><strong>The Quick Menu is always there.</strong> Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time, on any screen, on any firmware: iPod classic, RepriseOS, Rockbox, PodBox or RockPod. It opens over PodBox with Bluetooth, Wi-Fi and Audio Output settings inside. Turn the wheel to one, press Select/OK to open it, then press Menu/Back to close the menu and go back to your music.</p>
<h2>Hold and the power button</h2>
<p>The Y2 has no separate Hold switch. A short press of <strong>Power</strong> turns Hold on or off on a lit screen. While Hold is on, the wheel, buttons and Quick Menu are ignored, but music keeps playing. Press Power again to unlock. On a dark screen, Power only wakes the screen; if Hold was on, press it again to unlock. Hold Power for about 10 seconds to restart the Y2.</p>
<h2>When something sticks</h2>
<p>To restart, hold Menu/Back and Select/OK together and choose Restart iPod. Or hold Power for about 10 seconds, then press Power again to start it. Iridium’s Settings, then Reset: <strong>Set up again</strong> keeps your songs, and <strong>Erase microSD Card</strong> starts clean if you meant to.</p>
</article>''' +
onward('orange', '../rockbox/', 'PodBox is one Rockbox. The stock one is another.', 'Getting started with Rockbox'))

page('guide/rockpod/', 'Getting started with RockPod on the Y2', 'After RockPod is installed: FAT32 card, files on the drive, and RockPod’s own menus.', 'cyan',
lead('Getting started with&nbsp;RockPod.', 'RockPod is a Rockbox fork. Set the card up, copy your folders, and learn RockPod’s menus with the wheel.', y2('rockbox-audio.png', 320, 240, 'A Rockbox-family player showing a song', '../../assets/')) +
'''<article class="read">
<div class="aside"><p><strong>Have your music and files off the microSD card first.</strong> Flash RockPod first. The flash leaves the card as it is. Put the card in if it is out, then follow the questions. A new card is wiped and repartitioned as FAT32 for vPod on that first start, which RockPod reads.</p><p>RockPod is made by <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a>.</p></div>
<h2>Name, card, Wi-Fi</h2>
<p>The player asks your name and whether it may prepare the card as FAT32. Then Select is <strong>Choose a Network</strong> and Menu is <strong>Don't connect</strong>. If you join, type the password with the wheel. Play changes the letters. Previous deletes. Next is done. If it offers newer software, Select is <strong>Install</strong> and Menu is <strong>Use this version</strong>. A failed download offers <strong>Try Again</strong> or <strong>Use this version</strong>.</p>
<h2>RockPod opens</h2>
<p>RockPod greets you with its own menus. Files is still the honest way in: open a folder, press Select/OK, listen. Themes and plugins follow RockPod, not Apple’s Settings list.</p>
<h2>Put music on it</h2>
<p>Copy folders onto the iPod drive, eject, and play them from Files. Keep the folders named the way you like them. RockPod does not need an iTunes library to start.</p>
<h2>The Y2 extras and the Quick Menu</h2>
<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> The Rockbox add-ons for Wi-Fi, Bluetooth and YouTube Music are preview versions. They may change, and not every build carries every part yet. When they are present, look under Plugins, then Applications.</p>
<p><strong>The Quick Menu always works.</strong> Hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time, on any screen, on any firmware: iPod classic, RepriseOS, Rockbox, PodBox or RockPod. Bluetooth, Wi-Fi and Audio Output settings are in that menu. Turn the wheel to one, press Select/OK to open it, then press Menu/Back to close the menu and go back to your music.</p>
<h2>Hold and the power button</h2>
<p>The Y2 has no separate Hold switch. A short press of <strong>Power</strong> turns Hold on or off on a lit screen. While Hold is on, the wheel, buttons and Quick Menu are ignored, but music keeps playing. Press Power again to unlock. On a dark screen, Power only wakes the screen; if Hold was on, press it again to unlock. Hold Power for about 10 seconds to restart the Y2.</p>
<h2>When something sticks</h2>
<p>To restart, hold Menu/Back and Select/OK together and choose Restart iPod. Or hold Power for about 10 seconds, then press Power again to start it. Iridium’s Settings, then Reset: <strong>Set up again</strong> keeps the music, and <strong>Erase microSD Card</strong> starts clean when you ask it to.</p>
</article>''' +
onward('orange', '../rockbox/', 'RockPod is one Rockbox. The stock one is another.', 'Getting started with Rockbox'))

page('sync/', 'Put your music on it: Finder, iTunes, Apple Devices, Rhythmbox', 'How to fill the player from a Mac, a Windows PC or Linux, and why your computer thinks it is an iPod.', 'cyan',
lead('Plug it&nbsp;in.', 'Your computer says hello to an iPod. The iPod says hello back. Nobody mentions the elephant in the room.', y2('y2-connected.png', 480, 360, 'The Y2’s own screen after a sync with a Mac on 22 December: OK to Disconnect')) +
'''<section class="poster" data-poster="night"><div class="in"><h2>Which computer is on your&nbsp;desk?</h2>
<ul class="hosts pick"><li><a href="#mac">A Mac</a></li><li><a href="#windows">Windows</a></li><li><a href="#linux">Linux</a></li></ul></div></section>
<article class="read">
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
scene('yellow', '<h2 class="left">Two ways to pick up the&nbsp;phone.</h2><div class="right big"><p>When your computer calls, somebody on the player has to answer. Normally the iPod’s own software does, just like the real thing. That is called <strong>Default</strong>.</p><p>If your computer and the iPod can’t agree on something, switch to <strong>Alternative</strong> in the Quick Menu, under USB. Now the iPod takes a nap and Linux answers for it, in the same voice, with the same music.</p></div>') +
'''<article class="read">
<h2>The card format</h2>
<p>Card setup, resets and erases make a FAT32 (Windows format) card. It works with Windows, Linux and Macs, and it is the only kind Rockbox can read. HFS+ is an experimental option for developers only, under Iridium’s Settings, Developer.</p>
<p>To change an old Mac card, open Iridium’s Settings, Reset, Set up again. It erases the iPod’s part of the card, so fill it again afterwards.</p>
<h2>The one rule</h2>
<p>Eject before you unplug. An iPod writes its list of songs last, and if you pull the cable a moment too soon, that list is the thing that’s missing. The songs are there. The iPod just doesn’t know it.</p>
<p>Did it anyway? We all do. Plug it back in, choose <strong>Connect now</strong> in the Quick Menu, and eject properly this time.</p>
<h2>What we’ve seen with our own eyes</h2>
<p>On 22 December the Y2 took its music from Finder on a Mac, twice, was ejected, and played. USB passthrough is confirmed working on the Y2 on 24 December, with disk use disabled again in the menus so the iPod is not blocked by the Connecting/Synchronizing screen. Windows and Linux work on our test bench but haven’t met the player yet. <a href="../progress/">The full list is here.</a></p>
</article>''' +
onward('night', 'how-it-was-built/', 'All of this took a while.', 'How it was made.'))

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

page('progress/', 'What works tonight', 'An honest list: what has worked on the player itself, what works on the test bench, and what is still being written.', 'lime',
lead('What works tonight.', 'Three kinds of true. It worked on the player in our hands. It works on the test bench. Or not yet.', img('wheel/main-6.png', 320, 240, 'The iPod’s Settings row with its free space', lazy=False)) +
'''<article class="read">
<p>The bench is a computer that behaves like the Y2 and runs the very same software, so we can crash it as often as we like. It’s good at finding mistakes and bad at proving there are none. Only the player can do that, which is why the first column is the one that counts.</p>
<p>Last written on 24 December 2026. Where a check happened on the player later that day, the table says so.</p>
<div class="scroll wide"><table><thead><tr><th>What</th><th>On the player</th><th>On the bench</th><th>Still to come</th></tr></thead><tbody>
<tr><th>RepriseOS starts, menus, wheel</th><td>Yes</td><td>Yes</td><td>Side by side with a real iPod classic</td></tr>
<tr><th>Songs from Finder on a Mac</th><td>Yes, 22 December: synced, ejected, played</td><td>Yes</td><td>Windows, Linux, and a Mac card on the player</td></tr>
<tr><th>USB passthrough</th><td>Yes, 24 December: confirmed working. With disk use disabled again in the menus, the iPod is not blocked by the Connecting/Synchronizing screen</td><td>Yes</td><td>Windows and Linux on the player</td></tr>
<tr><th>Songs you hear</th><td>Played, but not yet recorded with a microphone</td><td>Yes. Mono songs crashed until 23 December, now they play</td><td>Speaker, headphones and Bluetooth, measured</td></tr>
<tr><th>Video (RepriseOS)</th><td>24 December: playback, pause/resume, replay and scrubber-OSD seeking work on the Y2 with the rebuilt runner. Three audio-clock sync bugs were fixed</td><td>Host decoder and audio-clock tests pass</td><td>Fix held Previous/Next recovery on the player (green plane); check the other movies</td></tr>
<tr><th>Video (Rockbox)</th><td>Not yet tested on the Y2</td><td>24 December: stock Rockbox 4.0 MPEG-1 playback and held Previous/Next seek pass on the Colima rig (software decode is slow on the rig)</td><td>Measure playback on the Y2</td></tr>
<tr><th>First set-up of an empty card</th><td>Once, Windows card</td><td>Both kinds of card</td><td>Again with the new package, start to finish</td></tr>
<tr><th>Click wheel games</th><td>Yes, 23 December: Pirates of the Caribbean starts. The full set was not retested</td><td>Yes: Bejeweled, PAC-MAN, Tetris, Vortex and others start and play</td><td>A full play-through on the player</td></tr>
<tr><th>Get More</th><td>Yes, 23 December: Get More works</td><td>Installs games, apps and additions, also on a card with none</td><td>A download followed from start to song on the player</td></tr>
<tr><th>YouTube Music</th><td>Searches and downloads. The songs didn’t show up in the library</td><td>Yes, all the way to playing</td><td>The fix on the player</td></tr>
<tr><th>Wi-Fi and Bluetooth menus</th><td>Yes</td><td>Yes</td><td>A headset for a whole day</td></tr>
<tr><th>Your language stays chosen</th><td>Yes, 23 December: no language question on two starts</td><td>Yes</td><td>A gentler way to switch off</td></tr>
<tr><th>Combination lock in Iridium</th><td>Not yet</td><td>Yes</td><td>Setting it and opening it on the player</td></tr>
<tr><th>Leaving the lock screen</th><td>Crashed RepriseOS on 23 December</td><td>Doesn’t happen</td><td>We think we know why. The fix is being written</td></tr>
<tr><th>Rockbox</th><td>Not on this version</td><td>Yes, with sound</td><td>Its first real run on the player</td></tr>
<tr><th>The desktop</th><td>On an earlier version</td><td>Yes</td><td>Again on this one</td></tr>
<tr><th>Voice recording</th><td>No</td><td>No</td><td>Connecting the Y2’s microphone to Voice Memos</td></tr>
<tr><th>FM radio</th><td>No</td><td>Only pieces of it, in tests</td><td>Learning how Apple’s iPod Radio Remote talks to an iPod, so that the iPod’s own Radio page can tune the Y2</td></tr>
<tr><th>Charging while it plays</th><td>Charges slowly</td><td>Can’t be tested there</td><td>A full hour, watched</td></tr>
</tbody></table></div>
<h2>Next on the list</h2>
<ol class="steps"><li>Put everything that works on the bench onto the player and live with it for a day.</li><li>Teach the iPod to fall asleep properly, so it always remembers.</li><li>Make the first package for everybody, and set it up like somebody who has never seen it before. Then do that again.</li></ol>
<p>Developers will find the tests, pictures and measurements behind every line in <a href="''' + DOC + '''FEATURES-AND-PROGRESS.md">Features and progress</a>.</p>
<p>The requested work against what was achieved, and where the Preview Release MVP stands, is in the <a href="''' + DOC + '''MVP-RETROSPECTIVE.md">MVP retrospective</a>.</p>
</article>''' +
onward('pink', 'credits/', 'It took more than four weeks, really.', 'Nobody builds this alone.'))

page('developers/', 'For developers: inside the vPod iPod Classic emulator and Iridium', 'Inside the vPod iPod Classic emulator and Iridium, the Linux distribution forked from Y2Linux: native ARM execution, device models, bridge and tests.', 'cyan',
lead('Take the back&nbsp;off.', 'vPod is an iPod Classic emulator. Iridium is the Linux distribution, forked from Y2Linux, that runs it. The story ends here and the engineering begins: addresses, traps and file names from now on.', img('extras-item.png', 480, 360, 'An item page drawn by our extension', lazy=False)) +
'''<article class="read">
<h2>The short version</h2>
<p>vPod runs iPod firmware for the S5L8702 (iPod classic) natively on the MT6582 of the Innioasis Y2. Guest code executes in place on a Cortex-A7. The runner supplies the MMU view, the privileged state and the devices. Iridium is the Linux side: selector, storage, radio, power, packages.</p>
<p>The longer engineering story, including the first bring-up, the trap cost and the guest firmware differences, is in <a href="../how-it-was-built/">How it was made</a>.</p>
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
<li><strong>Video.</strong> For RepriseOS, the host helper <code>podium-video</code> decodes H.264; the runner follows the guest’s own AAC clock by matching each decoded audio access unit against the movie’s sample table, then skips or restarts the picture on seeks. The 24 December Y2 run confirmed playback, pause/resume, replay and scrubber-OSD seeking (wheel moves the playhead, Center commits; log shows a 5,068 ms restart and the remaining 749 frames), and fixed three audio-clock sync bugs. Holding Next/Previous recovery remains a follow-up. For Rockbox, the stock MPEG player plays MPEG-1; playback and held Previous/Next seeking passed on the Colima rig with no Rockbox code change, and Y2 playback is not yet measured. <a href="''' + DOC + '''evidence/2026-12-24-video-swarm/repriseos-y2/README.md">RepriseOS Y2 evidence</a> and <a href="''' + DOC + '''evidence/2026-12-24-video-swarm/rockbox-video/README.md">Rockbox rig evidence</a>.</li>
<li><strong>USB.</strong> In Default mode the guest’s own device stack drives the port through raw-gadget. In Alternative mode Linux presents the same disk and serial number. USB passthrough is confirmed working on the Y2 on 24 December; with disk use disabled again in the menus, the iPod is no longer blocked by the Connecting/Synchronizing screen.</li>
<li><strong>FM radio (in progress, not supported yet).</strong> The long-term goal is to reverse engineer Apple’s iPod Radio Remote and present the Y2’s tuner to the firmware in its place. The remote is a serial accessory that speaks iAP and declares the RF Tuner lingo (0x07). Once it has identified itself, the firmware shows its own Radio menu. A model of it passes our unit tests; no song has come through it on the player. <a href="''' + DOC + '''FM-RADIO.md">What we know so far</a>.</li>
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
<p>The official extensions bundled in <code>firmware/guest/classic-2.0.5/extensions</code> are the stable packages from that RepriseOS catalog. Our own extensions (<code>wifi</code>, <code>bluetooth</code>, <code>voice-memos</code>, <code>youtube-music</code>, <code>credits</code>, <code>power-off</code>, <code>reprise-update</code>, <code>extension-manager</code> and <code>ext-diag</code>) are built from this repository and are not in the RepriseOS catalog.</p>
<p>Click-wheel games download as zips from <code>games/clickwheel-games</code> in <code>ryan-specter/y2linux-vpod</code>, with <code>y1-community/y2linux-vpod</code> as the fallback. The catalog of those zips is <code>firmware/poc/games/catalog-clickwheel.tsv</code>, generated by <code>tools/games-catalog</code>.</p>
<h3>Our own package repository and Linux payloads</h3>
<p>Our own extensions are packaged in <code>repriseOS-extensions/packages/</code> in this repository: <code>catalog-v1.json</code> (RepriseOS schema version 2, firmware id <code>660eb6ff</code>), the nine <code>.rvx</code> files, <code>linux/youtube-music.tar.gz</code>, and <code>rockbox/catalog-v1.tsv</code> with five <code>.rock</code> add-ons. The primary URL is <code>https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/repriseOS-extensions/packages/catalog-v1.json</code>; the <code>y1-community/y2linux-vpod</code> mirror has the same path. The device merges this catalog over the official RepriseOS catalog, so an own id wins, and every first-install zip embeds the whole folder at <code>/data/podium/own-extensions/</code> for offline first installs. The last live copy is cached at <code>/data/iridium/own-catalog.json</code>.</p>
<p>An extension release may also name a <code>linux</code> object: a gzipped tar of rootfs files (<code>usr/bin/...</code>, <code>etc/...</code>) for a program, script or dependency. <code>iridium-install</code> stages it with the <code>.rvx</code>, checks both SHA-256 hashes, extracts it to <code>/data/iridium/extensions/&lt;id&gt;/root/</code>, copies the files into the rootfs and keeps backups in <code>backup/</code>. A boot hook in <code>S90conduit</code> calls <code>iridium-install --restore-linux</code> after a rootfs update, and removing the extension restores the old files. The YouTube Music extension carries <code>iridium-youtube-ctl</code>, <code>podium-youtube</code> and <code>podium-ytauth</code> this way. The long-term plan is to distribute Iridium updates through Alpine Package Keeper; packaging Linux components inside extensions is the working mechanism now.</p>
<p>Our Rockbox add-ons are ordinary <code>.rock</code> plugins. Their TSV catalog lists id, name, version, SHA-256, size and filename. Packages and the on-device helper stage native plugins where a build's plugin ABI matches Rockbox 4.0, and generated hypercall plugins for other builds that have a plugin loader: Iridium, Wireless, Bluetooth, Wi-Fi, Wi-Fi setup, Audio Output and YouTube Music. These appear under Plugins, Applications. A fork that removed the plugin loader, such as PodBox 26.12.19, cannot show <code>.rock</code> entries; its host Quick Menu remains available. The Bluetooth and Wi-Fi add-ons are a work in progress. On every firmware, at any time, hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together to open the Quick Menu for Bluetooth, Wi-Fi and Audio Output settings.</p>
<p><strong>Update Extensions</strong> is in RepriseOS Get More..., Iridium Get More and the Quick Menu. The RepriseOS extension sends job op <code>40</code> (<code>JOB_OP_UPDATE</code> in <code>repriseOS-extensions/extensions/shared/job.h</code>); the runner maps op 40 to <code>iridium-install --update-all</code> in <code>firmware/runner/s5l8702.c</code>. The backend stages the newest release of every installed extension (following <code>requires</code> and Linux payload changes) plus every Rockbox add-on; <code>--apply</code> installs them while the guest is stopped. The full schema, payload example, environment variables, tests and release workflow are in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/EXTENSIONS.md">docs/EXTENSIONS.md</a>.</p></p>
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
tools/fetch-first-install-inputs baseline-324
CROSS=arm-linux-gnueabihf- tools/build-poc.sh
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \\
  firmware/rvx/extension-manager
make -C firmware/rockbox-plugins rocks
python3 tools/pack-own-extensions
python3 firmware/make-flash-package.py --experience vpod-reprise \\
  --release firmware/.cache/ci-inputs/y2linux/Y2Linux-1.0.0-beta.9.3.71-first-install \\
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
<p>Start with the <a href="''' + DOC + '''DEVELOPERS.md">developer guide</a>. It lists the same three paths as <a href="https://innioasis.app/developers.html">Innioasis Updater for developers</a>, which remains the reference for the publishing and manifest process.</p>
<h3>Upstream first</h3>
<p>Generic fixes belong upstream in the <a href="https://github.com/ryan-specter/y2linux-vpod">vPod Linux tree</a>. A firmware-specific change belongs in that firmware’s own project, or in an ordinary extension or addon written against the documented bridge. Do not fork the runner or patch host tools in a flavour repo. Keep every flavour on the same latest extensions and addons, and test the other firmwares before release.</p>
<p>Any improvement, bug fix or performance enhancement found while testing a firmware is checked for whether it benefits any firmware and, if it does, turned into a usable PR. The PR must be firmware-agnostic: it branches on hardware or protocol state, never on a firmware name or mode, and it must not regress a firmware where the feature already works. Run every firmware on the same path before opening it; a regression blocks the PR until fixed or reverted. Write one problem per PR with the evidence, the smallest change, the checks and what was not checked. The rule is in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/AGENTS.md">AGENTS.md</a> (section 2c) and the checklist is in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/.github/PULL_REQUEST_TEMPLATE.md">the pull request template</a>.</p>
<h2>Preview packages and their repositories</h2>
<p>Each preview release is a separate repository with the flashable <code>rom_y2.zip</code>, its release notes and a short build guide:</p>
<ul>
<li><a href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> and <a href="https://y1-community.github.io/repriseos-vpod/">site</a></li>
<li><a href="https://github.com/y1-community/rockbox-vpod/releases/tag/4.0">Rockbox preview</a> and <a href="https://y1-community.github.io/rockbox-vpod/">site</a></li>
<li><a href="https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19">PodBox preview</a> and <a href="https://y1-community.github.io/podbox-vpod/">site</a></li>
<li><a href="https://github.com/y1-community/rockpod-vpod/releases/tag/5.5">RockPod preview</a> and <a href="https://y1-community.github.io/rockpod-vpod/">site</a></li>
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
'''<section class="poster lead"><div class="in"><div class="left"><h1>How to get&nbsp;it.</h1><p class="big"><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE.</strong> Open Innioasis Updater CE, pick the firmware you want, and press Install. Other firmwares have preview builds on GitHub, with more set to land in Updater CE.</p><p><strong>These are iPod Classic firmwares for the Innioasis Y2.</strong> The project is for running the firmware you choose, whether that is the iPod software you remember, RepriseOS, Rockbox, or a Rockbox fork. The lists below put forks first, mark RepriseOS and Rockbox as recommended, and keep Iridium Full at the bottom for power users, tinkerers and developers.</p><p><strong>RepriseOS and Rockbox preview releases are in Updater CE now.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future. Testers can try any preview build, open a new issue on ryan-specter/y2linux-vpod, and see every firmware in the table below.</p><p class="updater-actions"><a class="go" href="#preview">Try a preview build</a> <a class="go" href="https://discord.gg/zHrT2zrcek">Discord</a></p></div><div class="right big"><p><strong>Flash first. Then put the microSD card in and follow the questions.</strong> The flash writes the player and leaves the card as it is. A new card is wiped and repartitioned for vPod on that first start, so your iPod gets its own partition. Back up the card first.</p><p>This page explains the paths now, so the first start is easy: what each firmware is for, which one to choose in Updater, and why Iridium Full waits at the bottom for power users, tinkerers and developers.</p><p><a href="#card-wipe">Your card</a> / <a href="#updater">The Updater path</a> / <a href="#flavours">Which firmware?</a> / <a href="#preview">Preview development builds</a></p></div></div></section>''' +
scene('pink', '<h2 class="left" id="card-wipe">The first start sets up the&nbsp;card.</h2><div class="right big"><p><strong>The flash leaves the microSD card as it is.</strong> Put the card in if it is out. A new card is wiped and repartitioned for vPod so one partition belongs to your iPod and the other is ordinary storage for the Y2. Copy your music and files off the card before that first start.</p><p>If the card already holds a vPod, setup keeps it and your music stays where it is. With no card, the player asks you to put one in.</p></div>') +
scene('lime', '<h2 class="off">In Innioasis&nbsp;Updater now.</h2><div class="off big"><p><strong>RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub. More firmwares will land in Updater CE in the future. There is nothing to pay for.</p><p class="updater-actions"><a class="go" href="#preview">See all preview builds</a> <a class="go" href="https://discord.gg/zHrT2zrcek">Discord</a></p><p>Installation is the same as any other Y2 firmware: connect the player, open Innioasis Updater CE, choose RepriseOS or Rockbox, and click Install.</p></div>') +
scene('night', '<h2 class="left" id="updater">Pick your firmware. Click&nbsp;Install.</h2><ol class="steps right big"><li>Back up the music and files on your Y2 and its microSD card first. Installing firmware writes the player. The first start then sets the card up for vPod.</li><li>Connect the Y2 to your computer and open <strong>Innioasis Updater CE</strong>.</li><li>In the firmware list for Y2, choose <strong>RepriseOS</strong> (recommended) or <strong>Rockbox</strong> (recommended). Their preview releases are available now.</li><li>For <strong>PodBox</strong>, <strong>RockPod</strong>, <strong>iPod classic</strong> or <strong>Iridium Full</strong>, use the preview build links in the table below. More firmwares will land in Updater CE in the future. Iridium Full is for power users, tinkerers and developers who want the Linux desktop; for everyday listening, choose RepriseOS or Rockbox.</li><li>Click <strong>Install</strong> and leave the cable alone until it finishes.</li><li>When the player starts, put the microSD card in if it is out, then follow the questions. Select is <strong>Choose a Network</strong>. Menu is <strong>Don\'t connect</strong>. If it offers newer iPod software, Menu is <strong>Use this version</strong>. A failed download offers <strong>Try Again</strong>.</li></ol>') +
scene('cyan', '<h2 class="left" id="flavours">Six builds, one&nbsp;choice.</h2><p class="big right">RepriseOS, Rockbox, PodBox, RockPod and iPod classic each start straight into their own firmware. Their menus are the firmware’s own; vPod and Iridium sit underneath and make the Y2 act like the iPod it expects. Iridium Full starts at the Iridium menu and adds the Linux desktop.</p>') +
'''<section class="poster" data-poster="paper"><div class="read">
<h2>Which one is for you?</h2>
<div class="scroll"><table><thead><tr><th>Firmware</th><th>What it is</th><th>Who it is for</th></tr></thead><tbody>
<tr><th>PodBox (fork)</th><td>A Rockbox fork by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a> with its own layout and changes. <a href="https://github.com/y1-community/podbox-vpod">Preview repository</a></td><td>Rockbox users who want PodBox.</td></tr>
<tr><th>RockPod (fork)</th><td>A Rockbox fork by <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a> with another take on the classic. <a href="https://github.com/y1-community/rockpod-vpod">Preview repository</a></td><td>Rockbox users who want RockPod.</td></tr>
<tr><th>RepriseOS (recommended)</th><td>The iPod software continued by the RepriseOS team, with our Wi-Fi, Bluetooth, YouTube Music and extension shelf added for the Y2. <a href="https://github.com/y1-community/repriseos-vpod">Preview repository</a></td><td>Most people who want a modern iPod with extra tricks.</td></tr>
<tr><th>Rockbox (recommended)</th><td>The most feature-complete and stable Rockbox port for the Y2, running the stable iPod Classic Rockbox firmware: folders, FLAC and Ogg, deep settings and themes. <a href="https://github.com/y1-community/rockbox-vpod">Preview repository</a></td><td>People with a carefully sorted library and firm opinions about equalizers.</td></tr>
<tr><th>iPod classic</th><td>Apple’s last iPod classic software, version 2.0.5, exactly as it was. <a href="https://github.com/y1-community/ipod-classic-vpod">Preview repository</a></td><td>People who want the original and nothing else.</td></tr>
<tr><th>Iridium Full</th><td>For power users, tinkerers and developers: Iridium Full with the Linux desktop. <a href="https://github.com/ryan-specter/y2linux-vpod">Main repository</a> / <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Preview 0.9.0</a></td><td>People who want Linux on a Y2 and like to tinker. Not the first choice for everyday listening.</td></tr>
</tbody></table></div>
<p><strong>In Innioasis Updater CE now:</strong> RepriseOS and Rockbox preview releases. Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future. One flavour per repository. The package file is always named <code>rom_y2.zip</code>, and the tag is the firmware version.</p>
</div></section>''' +
scene('pink', '<h2 class="off" id="why-iridium">Why is Iridium Full&nbsp;last?</h2><div class="off big"><p>Iridium Full is the toolbox for power users, tinkerers and developers who want the Y2 to be part iPod, part cyberdeck. It installs the Iridium menu and the Linux desktop. It is more than most people need if they just want music in their ears.</p><p>For everyday use, choose RepriseOS or Rockbox in Innioasis Updater CE now, or try another firmware’s preview build from GitHub. Each firmware is its own install, with the same vPod and Iridium support underneath, and it boots straight into the player. Try <a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0">Iridium Full preview 0.9.0</a> only if you want the desktop and the developer tools.</p></div>') +
'''<section class="poster" data-poster="paper"><div class="read">
<h2 id="preview">Preview development builds</h2>
<p>These are the iPod Classic firmwares available to install on an Innioasis Y2, listed as preview development builds for testers. <strong>RepriseOS and Rockbox preview releases are available in Innioasis Updater CE now.</strong> Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future. Each firmware has its own repository and release notes. Report issues by opening a new issue on <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">ryan-specter/y2linux-vpod</a>.</p>
''' + preview_notes() + '''
<p>Every preview package is built honestly: the release notes say what was built, what was tested and what was not. Read <a href="../progress/">What works tonight</a> for the current hardware table, and do not treat a preview package as a finished release.</p>
<div class="aside"><p><strong>Before any install:</strong> copy your music and anything else you care about off the Y2 and off the microSD card. The flash writes the player and leaves the card as it is. Put the card in after that, then follow the first-start questions. A new card is wiped and repartitioned for vPod so your iPod gets its own partition. Keep the player on charge. Do not unplug it while Updater is writing. The first boot can take longer than usual.</p></div>
<h2>If something goes wrong</h2>
<p>If the player does not answer, hold Power for about 10 seconds to restart the Y2, then press Power again to start it. If Updater cannot see it, try another USB cable or port and keep the player plugged in while Updater looks. The <a href="../guide/">Getting started</a> page and <a href="../examples/">Everyday examples</a> have the rest of the small answers.</p>
<p>Questions, bugs and kind words belong in a <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">new issue</a> on ryan-specter/y2linux-vpod. Bring the firmware name and version when you write.</p>
</div></section>''' +
scene('yellow', '<h2 class="off">That is the whole&nbsp;path.</h2><div class="off big"><p>Choose <strong>RepriseOS</strong> or <strong>Rockbox</strong> in Innioasis Updater CE, click Install, and let it finish. For the other firmwares, use a preview build from GitHub. Then put the microSD card in if it is out, and follow the questions on the player. More firmwares will land in Updater CE later. Report issues, and decide which firmware fits your pocket.</p><p class="updater-actions"><a class="go" href="#preview">Try a preview build</a> <a class="go" href="https://discord.gg/zHrT2zrcek">Discord</a> <a class="go" href="../guide/">Getting started</a></p></div>'))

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
scene('cyan', '''<div class="in"><div class="left"><h1>Two ways to get the iPod look on a&nbsp;Y2.</h1><p class="big">One draws an iPod on Android. The other runs iPod firmware itself.</p></div><div class="right big"><p><strong><a href="https://github.com/ClassyPlayer/Classy">Classy</a></strong> is a custom Android launcher and firmware project with a fork of JJ Launcher that recreates the iPod Classic look on the Y2 and Y1. It is GPLv3 and its source is public. It does not run iPod firmware.</p><p><strong>Iridium and vPod</strong> run the real iPod Classic, RepriseOS and Rockbox firmware on the same Y2 hardware. That brings the original menus and wheel behavior, the RepriseOS extension catalog, our own extensions and Linux payloads, and Rockbox add-ons for every fork.</p></div></div>''') +
'''<article class="read">
<p class="note">This is a comparison of two different designs, not a claim that one is always better. Classy is a lightweight Android interface that looks like an iPod; Iridium and vPod are an emulator and Linux distribution that execute real iPod firmware. They solve different problems. Details about Classy come from its public project, and features change, so read its repository for the current device support and apps.</p>
<h2>What each one is</h2>
<p><strong>Classy.</strong> Classy is an Android application and custom launcher/firmware project, with a fork of JJ Launcher, built to make an Innioasis Y2 or Y1 look and feel like an iPod Classic. It draws iPod-style menus and screens in Android. It is a skin and launcher, not Apple's iPod software: it does not load Apple's 2.0.5 firmware, RepriseOS or Rockbox, and it does not use the RepriseOS extension format.</p>
<p><strong>Iridium and vPod.</strong> vPod is an iPod Classic emulator that executes real ARM firmware for the S5L8702 on the Y2's CPU. Iridium is the Linux distribution underneath it, forked from Y2Linux. The same package can run Apple iPod Classic 2.0.5, RepriseOS 0.5.5, Rockbox 4.0, PodBox and RockPod. The firmware supplies its own menus, click wheel behavior, audio path and USB identity; Iridium supplies storage, radio, power and the extension bridge. Every flavour in our preview releases ships the same extensions, own package catalog, Linux payloads, Rockbox add-ons and HFS+ fixes.</p>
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
<tr><th>Our Y2 extensions</th><td>Android apps or launcher features instead</td><td>Wi-Fi, Bluetooth, YouTube Music, Credits, Power Off, Get More, Update RepriseOS, ExtDiag and Voice Memos as RepriseOS extensions</td></tr>
<tr><th>Linux programs inside extensions</th><td>Android apps, not RepriseOS Linux payloads</td><td>Extension releases can carry a tar.gz of programs, scripts and dependencies that self-stage, restore after a rootfs update and back up old files</td></tr>
<tr><th>Rockbox add-ons</th><td>No Rockbox</td><td>Our .rock add-ons install into every .rockbox and .rockbox-* profile whose build has a plugin loader; PodBox 26.12.19 has none. The Bluetooth and Wi-Fi add-ons are a work in progress; the Quick Menu opens with Menu/Back + Select/OK at any time on any firmware</td></tr>
<tr><th>Click-wheel games and homebrew</th><td>Depends on what apps the launcher offers; not the iPod game catalog</td><td>Click-wheel games from our repository plus RepriseOS homebrew games and apps from the same catalog as the desktop installer</td></tr>
<tr><th>Finder, iTunes, Apple Devices and Rhythmbox sync</th><td>Android file transfer is not the iPod firmware's USB stack; check Classy's docs for its transfer options</td><td>Yes, as a real iPod through Default passthrough, or through Alternative USB mode when the guest is stopped</td></tr>
<tr><th>Menus, Cover Flow and wheel</th><td>Recreated in Android</td><td>Drawn and handled by the actual firmware</td></tr>
<tr><th>Bluetooth and Wi-Fi hardware</th><td>Android platform features; use depends on the launcher</td><td>Y2 radio services exposed to the guest through extensions and Quick Menu; live Y2 checks are still listed in progress</td></tr>
<tr><th>YouTube Music</th><td>Depends on which Android apps are installed</td><td>Our YouTube Music extension and its Linux helper payload download songs to the iPod drive</td></tr>
<tr><th>Updates</th><td>Follow Classy's Android release process</td><td>Y2Linux/Iridium signed update channel, Update RepriseOS, Update Extensions and live extension catalogs</td></tr>
<tr><th>Linux desktop</th><td>No</td><td>Yes, the Iridium desktop is included in Iridium Full</td></tr>
<tr><th>FM radio and voice recording in the iPod UI</th><td>Depends on Android apps and hardware support</td><td>Not supported yet in our iPod firmware path; see the progress page</td></tr>
<tr><th>Licence and source</th><td>GPLv3 Android project</td><td>Open project code with GPL-3.0 components and respect for each firmware's own licence</td></tr>
</tbody></table></div>
<h2>Where Classy makes sense</h2>
<p>Choose Classy if you mainly want an Android player that looks like an iPod, if you prefer a launcher to emulation, or if you do not need Apple firmware, RepriseOS extensions, Rockbox or the iPod USB identity. It is a focused project by its own authors, it is open source under GPLv3, and for a simple iPod-style Android front end it avoids the overhead of running another operating system inside Android.</p>
<h2>Where real iPod firmware makes sense</h2>
<p>Choose Iridium and vPod if you want the software that actually shipped on the iPod, or the RepriseOS and Rockbox communities' firmware, running on a Y2. That is what unlocks the extension catalog, Get More, Update Extensions, our Linux payloads, Rockbox add-ons across forks, click-wheel games and real iPod sync. It is also the only route here that can carry Apple's own 2.0.5 menus and Cover Flow without recreating them.</p>
<p>Both routes are valid. The honest difference is scope: Classy recreates the look inside Android, while Iridium and vPod bring the real firmware and its ecosystem to the Y2 hardware. Our preview releases are still being tested on real Y2 units; the <a href="../progress/">progress page</a> says what is verified and what is not.</p>
<p class="small">Classy project: <a href="https://github.com/ClassyPlayer/Classy">ClassyPlayer/Classy on GitHub</a>. Correct something here by <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">opening an issue</a>.</p>
</article>''' +
onward('cyan', 'cost/', 'What does a restomod cost?', 'iPod Classic vs Y2 costs') +
onward('pink', 'developers/', 'Take the back off.', 'For developers'))

page('cost/', 'iPod classic restomod vs Innioasis Y2: cost comparison', 'What an iPod Classic restomod really costs next to an Innioasis Y2 running free Iridium and vPod software: batteries, storage, adapters, cases, Bluetooth mods, mail-in services and local prices.', 'lime',
scene('lime', '''<div class="in"><div class="left"><h1>Restore an iPod, or start with a&nbsp;Y2?</h1><p class="big">One costs more than the player. The other already has Wi-Fi and Bluetooth inside.</p></div><div class="right big"><p>An iPod Classic restomod means buying a used player, opening it and fitting a new battery, a storage adapter and a memory card. Many also fit a new case or a Bluetooth mod. A <strong>Y2 plus Iridium and vPod</strong> is a new device at a lower entry price, with Wi-Fi, Bluetooth, USB-C and a microSD slot built in, and our software is free.</p><p>The tables below compare the real cost of both routes in US dollars and in local currencies for several markets.</p></div></div>''') +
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
<tr><th>Repair and support</th><td>Parts and mail-in services are available; older players may fail elsewhere</td><td>New hardware warranty and a community project; preview software still being hardened on real Y2 units</td></tr>
</tbody></table></div>
<p>So the fair summary is not that one device wins every time. If you want an original Apple iPod with new parts inside, a restomod is the only way to keep that hardware, and the cost reflects the donor player, skilled work and add-ons. If you want the iPod firmware experience with Wi-Fi, Bluetooth, a memory card slot, modern charging and free, extensible software, the Y2 plus Iridium and vPod costs less before you add Bluetooth or a case to an iPod. Check the <a href="../progress/">progress page</a> for what is verified on Y2 hardware today.</p>
<p class="small">Prices checked 23 December 2026. Sources include public retail, marketplace, maker-store and mod-service listings; local figures outside the US are approximate. Corrections are welcome by <a href="https://github.com/ryan-specter/y2linux-vpod/issues/new">opening an issue</a>.</p>
</article>''' +
onward('lime', 'classy/', 'Another approach: an Android iPod launcher.', 'Classy compared') +
onward('cyan', 'get/', 'Ready to pick a firmware?', 'How to get it'))
