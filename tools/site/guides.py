"""The how-to pages: every button, finding your way, everyday tasks. gen.py runs this after pages.py, with its helpers.

A key's drawing alone is hard to look up, so tables use key(): the drawing and the name beside it.
The pictures in www/assets/guide/ are real screens with made-up songs, networks and devices.
"""
import os, struct


def size(f):
    """Width and height of a picture in www/assets/guide/, read from its own header."""
    with open(os.path.join(OUT, 'assets/guide', f), 'rb') as h: return struct.unpack('>II', h.read(24)[16:24])


def key(name):
    """A button as it is drawn on the player, followed by its name in words."""
    return '<span class="key"><span aria-hidden="true">%s</span> <kbd>%s</kbd></span>' % (name, name)


def table(head, rows):
    """A key table. On a phone the cells stand below each other, so in a table of three columns each carries its title.
    A row with one cell too few says the same for both columns."""
    def cells(r):
        if len(r) < len(head): return '<td colspan="%d">%s</td>' % (len(head) - 1, r[1])
        return ''.join('<td%s>%s</td>' % (' data-th="%s"' % t if len(head) > 2 else '', c) for t, c in zip(head[1:], r[1:]))
    return ('<div class="scroll spec keys"><table><thead><tr>%s</tr></thead><tbody>%s</tbody></table></div>'
            % (''.join('<th scope="col">%s</th>' % h for h in head), ''.join('<tr><th scope="row">%s</th>%s</tr>' % (r[0], cells(r)) for r in rows)))


def shots(*items, three=False):
    """Screens side by side, each with what it shows: (file, what is on it, caption). Three in a row only when their letters are large."""
    return '<div class="shots%s">%s</div>' % (' three' if three else '', ''.join(
        img('guide/' + f, *size(f), alt, cap=cap) for f, alt, cap in items))


# The front of the player, drawn from its photograph (611 x 990): same place and size for every part.
FRONT = '''<svg class="front" viewBox="0 0 1190 1010" role="img" aria-labelledby="front-name">
<title id="front-name">The front of the Y2. Above the screen's lower half, on the right edge: Volume, and below it Power, which is also Hold. On the wheel: Menu/Back at the top, Previous on the left, Next on the right, Play/Pause at the bottom, and Select/OK in the middle.</title>
<g transform="translate(262 10)">
<path class="fill" d="M600 130h12a6 6 0 0 1 6 6v168a6 6 0 0 1-6 6h-12zM600 385h12a6 6 0 0 1 6 6v68a6 6 0 0 1-6 6h-12z"/>
<rect class="body" x="8" y="4" width="594" height="982" rx="64"/>
<rect class="fill" x="53" y="43" width="505" height="409" rx="22"/>
<image href="../assets/wheel/main-0.png" x="66" y="68" width="479" height="359"/>
<circle class="body" cx="306" cy="712" r="183"/><circle class="body" cx="306" cy="712" r="67"/>
<path class="fill" d="M163 698h5v23h-5zM187 698v23l-18-11.5zM206 698v23l-18-11.5zM449 698h-5v23h5zM425 698v23l18-11.5zM406 698v23l18-11.5zM276 809l15 10.5-15 10.5zM292 809h4v21h-4zM298 809h4v21h-4zM322 811h17v17h-17z"/>
<path class="line" d="M304 832l12-25M291 612l14-25M287 610h-10a7 7 0 0 0 0-14h-10M273 589l-7 7 7 7M313 588h9v9h-9zM313 604h9v9h-9zM330 604h9v9h-9zM334.500 586l6.500 6.500-6.500 6.500-6.500-6.500z"/>
<path class="turn" d="M350.500 503A214 214 0 0 1 449 553M261.500 503A214 214 0 0 0 163 553"/>
<path class="fill" d="M468.500 570.400L460.600 540.400 437.800 565.600zM143.500 570.400L151.400 540.400 174.200 565.600z"/>
</g>
<path class="lead-line" d="M884 230h38M884 435h38M614 610h308M724 720h198M616 830h306M412 720H244M404 660H244M548 762L436 862H244"/>
<circle class="fill" cx="404" cy="660" r="10"/><circle class="fill" cx="548" cy="762" r="10"/>
<g class="names-r"><text x="936" y="246">Volume</text><text x="936" y="451">Power,</text><text x="936" y="505">also Hold</text><text x="936" y="626">Menu/Back</text><text x="936" y="736">Next</text><text x="936" y="846">Play/Pause</text></g>
<g class="names-l"><text x="230" y="676">Wheel</text><text x="230" y="736">Previous</text><text x="230" y="878">Select/OK</text></g>
<g class="ways"><text x="744" y="546">down</text><text x="384" y="548" class="l">up</text></g>
</svg>'''

BOTH = key('Menu/Back') + ' + ' + key('Select/OK')
page('controls/', 'Every button on the Y2: RepriseOS, iPod classic and Rockbox', 'What the wheel and the buttons of the Innioasis Y2 do in RepriseOS, the iPod classic software and Rockbox: every press, long press and pair of buttons.', 'yellow',
lead('Every button.', 'A wheel and five buttons on the front. Volume and Power on the right side. This page says what each one does.', FRONT, 'left5', 'right7',
     go=pick('', lambda s: '?firmware=%s#%s' % (s, {'rockbox': 'rockbox', 'podbox': 'rockbox', 'rockpod': 'rockbox'}.get(s, 'ipod')))) +
'''<article class="read">
<h2>The same everywhere</h2>
<p>These work at any time, with every firmware, on every screen.</p>''' +
table(('You do this', 'This happens'), (
  ('Hold <kbd>Power</kbd> for 0.5 seconds', 'Opens the Quick Menu on every firmware, with or without releasing (default on). When opened while Hold is on, an <strong>Unlock</strong> row appears at the top. Turn off <strong>Hold Power for Quick Menu</strong> in <strong>Quick Menu &gt; Advanced</strong> to restore ' + BOTH + '.'),
  ('Press ' + BOTH + ' together', 'Opens the Quick Menu when <strong>Hold Power for Quick Menu</strong> is off in <strong>Quick Menu &gt; Advanced</strong>.'),
  ('Press <kbd>Power</kbd> once', 'On a lit screen: locks or unlocks the controls (Hold on or off). While Hold is on, the wheel and buttons do nothing, music keeps playing, and a padlock appears in the status bar. On a dark screen: the first press wakes the backlight; press again while lit to lock or unlock.'),
  ('Hold <kbd>Power</kbd> for about 1.5 seconds, while the player is off', 'Switches the player on. A shorter press does nothing.'),
  ('Long press on <kbd>Power</kbd>, 10 seconds', 'Restarts the player. Hold Power for about 1.5 seconds to start it again.'),
  ('Press both <kbd>Volume</kbd> buttons together', 'Takes a screenshot. It waits in the Photos folder once you shut the iPod software down.'),
  ('Press ' + key('Previous') + ', ' + key('Next') + ' and ' + key('Play/Pause') + ' together', 'Toggles crisp native 240p and full-screen scaled 360p. Press again to switch back.'),
)) + '''
<p>A <strong>long press</strong> means: keep the button down for about a second.</p>
<h2 id="hold">Hold, the lock icon and the backlight</h2>
<p>On the Y2, <strong>Power</strong> is also Hold. One short press on a lit screen locks the controls or unlocks them. On a dark screen the first press only wakes the backlight and does not change Hold; press it again while the screen is lit to lock or unlock. While Hold is on, the wheel and front buttons are ignored (pocket-safe), while holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top (if you opted out, <strong>Menu/Back + Select/OK</strong> stays ignored while Hold is on). Music keeps playing, and a padlock shows in the status bar. The backlight still goes dark after the time in the firmware’s own settings, whether Hold is on or not.</p>
<div data-for="ipod"><p><strong>Where the padlock is:</strong> in RepriseOS and iPod classic it is in the top status bar, beside the battery. On a real iPod classic the physical Hold switch is on the top edge; the Y2 does the same job with Power.</p></div>
<div data-for="rockbox"><p><strong>Where the padlock is:</strong> Rockbox, PodBox and RockPod show it in the theme’s status area on the Now Playing screen. Rockbox’s usual theme has a small gold padlock beside the battery; other themes draw their own.</p></div>
<h3 id="backlight">Backlight time and brightness</h3>
<div class="scroll"><table><thead><tr><th>Firmware</th><th>Where to change it</th></tr></thead><tbody>
<tr><th>RepriseOS and iPod classic</th><td><strong>Settings &gt; Backlight</strong> for how long the screen stays lit (Off, 2, 5, 10, 20 or 30 seconds, or Always On; a new player starts at 10 seconds). <strong>Settings &gt; Brightness</strong> for the light level.</td></tr>
<tr><th>Rockbox, PodBox, RockPod</th><td><strong>Settings &gt; General Settings &gt; Display &gt; LCD Settings</strong>: <strong>Backlight</strong> (Never, Always or 1 to 90 seconds; a new install starts at 5 seconds), <strong>Brightness</strong>, <strong>Backlight (While Plugged In)</strong> and <strong>Backlight on Hold</strong>.</td></tr>
<tr><th>Iridium’s own menu</th><td>No separate setting: it uses the last timeout and brightness your firmware had, so it matches what you chose inside the iPod.</td></tr>
</tbody></table></div>
<div data-for="ipod"><h2 id="ipod">RepriseOS and iPod&nbsp;classic</h2>
<p>These two use the same buttons in the same way.</p>''' +
table(('Button', 'In a menu or a list', 'On the Now Playing screen'), (
  ('Turn the wheel clockwise', 'Goes down.', 'Louder.'),
  ('Turn the wheel counter-clockwise', 'Goes up.', 'Quieter.'),
  (key('Select/OK'), 'Opens the line. On a song: plays it.', 'Shows the next thing below the cover: the place in the song, then the stars, then shuffle.'),
  ('Long press on ' + key('Select/OK'), 'On a song: a small menu, for example to put it on a playlist.', 'The same small menu for the song that plays.'),
  (key('Menu/Back'), 'One step back.', 'Back to the list. The song plays on.'),
  ('Long press on ' + key('Menu/Back'), 'Straight to the main menu.'),
  (key('Play/Pause'), 'Plays the chosen song. If one plays already: pause, and on again.', 'Pause, and on again.'),
  (key('Next'), 'The next song.'),
  (key('Previous'), 'The song from the start. Twice: the song before.'),
  ('Long press on ' + key('Next') + ' or ' + key('Previous'), 'Winds the song on or back.'),
  ('Long press on ' + key('Play/Pause'), 'The music pauses and the screen goes dark. The next press on any button wakes it.'),
  ('<kbd>Volume</kbd> on the side', 'Louder or quieter.'),
)) +
shots(('os-position.png', 'The Now Playing screen in RepriseOS with a small mark on the line that shows the place in the song', 'One press on Select/OK. Now the wheel moves through the song.'),
      ('os-stars.png', 'The same screen with five dots below the cover', 'The second press. The wheel sets the stars.'),
      ('os-shuffle.png', 'The same screen with a switch for shuffle: Off, Songs, Albums', 'The third press. The wheel sets shuffle.'), three=True) +
'''
</div><div data-for="rockbox"><h2 id="rockbox">Rockbox</h2>
<p>One thing is different from an iPod, and it is the one that catches everybody: ''' + key('Previous') + ''' goes one step back. ''' + key('Menu/Back') + ''' jumps to the main menu.</p>''' +
table(('Button', 'In menus and in Files', 'While a song is on the screen'), (
  ('Turn the wheel clockwise', 'Goes down.', 'Louder.'),
  ('Turn the wheel counter-clockwise', 'Goes up.', 'Quieter.'),
  (key('Select/OK'), 'Opens the line. On a song: plays it.', 'Back to the list the song is in.'),
  ('Long press on ' + key('Select/OK'), 'Opens the context menu for this line.', 'Opens the context menu for this song.'),
  (key('Previous'), 'One step back.', 'The song from the start. Twice: the song before.'),
  (key('Next'), 'Opens the line, the same as Select/OK.', 'The next song.'),
  ('Long press on ' + key('Next') + ' or ' + key('Previous'), 'Moves long names sideways, so that you can read them.', 'Winds the song on or back.'),
  (key('Menu/Back'), 'The main menu.', 'The main menu. The song plays on.'),
  ('Long press on ' + key('Menu/Back'), 'The quick screen.'),
  (key('Play/Pause'), 'In Files: to the song that is playing.', 'Pause, and on again.'),
  ('Long press on ' + key('Play/Pause'), 'In Files: stops the music.', 'Stops the music.'),
  ('<kbd>Volume</kbd> on the side', 'Nothing in Rockbox 4.0. These buttons map to the iPod’s headphone-remote volume buttons. Most Rockbox builds omit the <a href="https://terminalbytes.com/reverse-engineering-ipod-classic-mikey-chip/">Mikey chip</a> driver they need, and the Y2’s 3.5 mm jack does not support inline remote button controls. Turn the wheel on Now Playing to set the volume.'),
)) +
'''
<h3 id="quick-screen">The quick screen</h3>
<p>A long press on Menu/Back opens it. What stands on the left belongs to the left button, Previous. What stands on the right belongs to the right button, Next. Press the button and the setting changes. The wheel sets the volume. Select/OK closes the screen.</p>''' +
shots(('rb-quick.png', 'The quick screen in Rockbox with Shuffle on the left and Repeat on the right', 'Previous changes Shuffle. Next changes Repeat.')) +
'''
<h3 id="context-menu">The context menu</h3>
<p>A long press on Select/OK opens it. It lists what you can do with the song or folder you are on: put it on a playlist, play it next, look at its details, delete it. On the screen of a playing song it also has the sound settings and the bookmarks.</p>''' +
shots(('rb-context-file.png', 'The context menu in Rockbox with Playing Next, Add to Playlist, Rename, Cut, Copy and Delete', 'The context menu of a song in Files.'),
      ('rb-context-playing.png', 'The context menu in Rockbox with Current Playlist, Sound Settings, Playback Settings and Bookmarks', 'The context menu while a song plays.')) +
'''
<h3 id="letters">Typing in Rockbox</h3>
<p>When Rockbox needs a word, it shows all letters at once. The word grows in the line above them.</p>''' +
table(('Button', 'On the letters'), (
  (key('Previous') + ' and ' + key('Next'), 'One letter to the left or to the right.'),
  ('Turn the wheel', 'One line down or up.'),
  (key('Select/OK'), 'Takes the letter.'),
  ('A wrong letter', 'Turn counter-clockwise until you are up in the word itself. Select/OK now deletes the last letter.'),
  (key('Play/Pause'), 'Ready.'),
  (key('Menu/Back'), 'Leaves without the word.'),
)) +
shots(('rb-yt-typed.png', 'The letters in Rockbox with the word joplin typed above them', 'The word joplin, typed with the wheel, Previous and Next.'),
      ('rb-letters-delete.png', 'The same screen with the line of the word lit up', 'The line with the word is lit. Now Select/OK deletes the last letter.')) +
'''
<h3>On other Rockbox screens</h3>''' +
table(('Screen', 'Buttons'), (
  ('A question with yes or no', 'Select/OK is yes. Any other button is no.'),
  ('A setting with a value', 'Turn the wheel to change it. Select/OK keeps it. Menu/Back leaves it as it was.'),
  ('The list of bookmarks', 'Select/OK plays from there. A long press on Menu/Back deletes the bookmark.'),
  ('Pitch', 'Turn the wheel to change it. A long press on Select/OK sets it back. Menu/Back leaves.'),
)) +
'''
<p>All other screens are in <a href="https://www.rockbox.org/manual.shtml">Rockbox’s own manual</a>. Look for the iPod Classic there: the Y2 has the same buttons in the same places.</p>
</div><h2 id="nothing-happens">Nothing happens when you press?</h2>
<p>Then Hold is on. Look for the padlock in the status bar. Press <strong>Power</strong> once on a lit screen and try again. If the screen is dark, the first press only wakes the backlight and does not change Hold; press it again while the screen is lit to unlock the controls. There is no separate Hold switch on the Y2.</p>
<p>If that does not help, keep Power pressed for 10 seconds. The player restarts, and your music stays where it is.</p>
</article>''' +
onward('lime', 'finding-your-way/', 'Now you know the buttons.', 'Find your way&nbsp;around.'), head=route('parts'))


def tree(rows):
    """A menu as a tree: every row of its first screen, and beside it the rows behind it."""
    return '<ul class="tree">%s</ul>' % ''.join('<li><strong>%s</strong>%s</li>' % (name, '<span>%s</span>' % inside if inside else '') for name, inside in rows)


def place(f, alt, name, text, h='h3'):
    """One of the three places in an overview: its real screen, its name, what it is for."""
    return '<li>%s<%s>%s</%s><p>%s</p></li>' % (img('guide/' + f, *size(f), alt), h, name, h, text)


page('finding-your-way/', 'Finding your way: the menus of RepriseOS, iPod classic, Rockbox and Iridium', 'A map of every menu on the Innioasis Y2: RepriseOS, the iPod classic software, Rockbox, the Quick Menu and Iridium, and how to get back.', 'lime',
lead('Find your&nbsp;way.', 'The player has two menus. One belongs to your firmware, and your music is in it. The other one is Iridium’s, with updates, the card and more to install. The Quick Menu stands between them.', y2('wheel/main-0.png', 480, 360, 'The main menu of RepriseOS'),
     go=pick('', lambda s: '?firmware=%s#%s' % (s, {'rockbox': 'rockbox', 'podbox': 'rockbox', 'rockpod': 'rockbox', 'iridium': 'iridium'}.get(s, 'ipod')))) +
'''<article class="read">
<h2 id="map">Three places</h2>
<ol class="places wide">''' +
place('os-main.png', 'The main menu of RepriseOS with Music, Videos, Photos and Podcasts', 'Your firmware', 'RepriseOS, iPod classic or Rockbox. The player starts here. Your music is here.') +
'<li class="hop"><p>Hold <kbd>Power</kbd> for 0.5 s</p><p class="back">' + key('Menu/Back') + '</p></li>' +
place('qm-menu.png', 'The Quick Menu with FM Radio, USB, Wi-Fi, Bluetooth, Output and Wireless Audio', 'Quick Menu', 'Opens over your firmware on every screen while music keeps playing. Hold Power for 0.5 s, with or without releasing (or ' + BOTH + ' if opted out in Advanced). Shows an Unlock row at the top when Hold is on.') +
'<li class="hop"><p>Choose Shut Down iPod</p></li>' +
place('ir-home.png', 'Iridium’s menu with Start RepriseOS, Get More, Settings and Power Off Y2', 'Iridium', 'The menu behind your firmware. Updates, the microSD card and the player’s name are here.') +
'''<li class="home-run"><p>Choose the first row. It is called Start RepriseOS, Start iPod Classic or Start Rockbox&nbsp;6G.</p></li>
</ol>
<h2 id="back">Back to Iridium</h2>
<p>You are in your firmware and want to update it, or set up the card.</p>
<ol class="steps">
<li>Hold <strong>Power</strong> for 0.5 seconds, with or without releasing (or press ''' + BOTH + ''' if you opted out in <strong>Advanced</strong>). The Quick Menu opens.</li>
<li>Turn the wheel clockwise to <strong>Shut Down iPod</strong>. Press Select/OK.</li>
<li>Confirm with Select/OK. Iridium’s menu opens.</li>
</ol>''' +
shots(('qm-shutdown.png', 'The Quick Menu with Shut Down iPod chosen', 'Shut Down iPod in the Quick Menu.'),
      ('qm-shutdown-ask.png', 'The question: Shut down your iPod? Iridium’s menu opens. Cancel or Shut Down', 'Select/OK shuts it down. Menu/Back leaves everything as it is.')) +
'''
<p>To go on listening, choose the first row in Iridium’s menu. If you switch the player off and on again, it goes straight to your firmware by itself.</p>
</article>''' +
scene('cyan', '<div class="left5"><h2 id="ipod">RepriseOS and iPod&nbsp;classic.</h2><p class="big">Both have the same main menu. The rows on black are only in RepriseOS.</p>' + img('guide/os-extras.png', 480, 360, 'Extras in RepriseOS with Clocks, Calendars, Contacts, Alarms, Games, Apps, Get More and YouTube Music', cap='Extras in RepriseOS.') + '</div><div class="right7">' + tree((
  ('Music', 'Cover Flow, Genius Mixes, Playlists, Artists, <mark>Album Artists</mark>, Albums, Compilations, Songs, Genres, Composers, Audiobooks, <mark>Up Next</mark>, Search'),
  ('Videos', 'Movies, Rentals, TV Shows, Music Videos, Video Playlists, Settings'),
  ('Photos', 'All Photos, your albums, Settings'),
  ('Podcasts', 'One row for each podcast'),
  ('Extras', 'Clocks, Calendars, Contacts, Alarms, Games, <mark>Apps</mark>, <mark>Get More...</mark>, <mark>YouTube Music</mark>, Notes, Screen Lock, Stopwatch'),
  ('Radio', 'Shows in <strong>FM Radio &gt; On</strong> (native Radio screen) or <strong>Alt</strong> (Iridium Classic Radio player) when 3.5 mm headphones are plugged in as the antenna.'),
  ('Voice Memos', 'Voice recording is not supported yet. <a href="../ipod-classic/#not-yet">Why, and what is planned</a>.'),
  ('Settings', 'About, <mark>Folder Sync</mark>, Shuffle, Repeat, Main Menu, Music Menu, Volume Limit, Backlight, Brightness, <mark>Wi-Fi</mark>, <mark>Appearance</mark>, <mark>Bluetooth</mark>, Audiobooks, EQ, Sound Check, Clicker, Date &amp; Time, Sort By, Language, Legal, <mark>CFW Info</mark>, <mark>Power Off</mark>, <mark>Update RepriseOS</mark>, <mark>USB Debug</mark>, Reset Settings'),
  ('Shuffle Songs', 'Plays everything, mixed'),
  ('Now Playing', 'Only while something plays: back to that song'),
)) + '<p class="big">Main Menu and Music Menu in Settings are lists of these rows. Switch off what you never use, and the menu gets shorter.</p></div>', 'ipod') +
scene('orange', '<div class="left5"><h2 id="rockbox">Rockbox.</h2><p class="big">Rockbox shows your folders as they are on the card. ' + key('Previous') + ' is the way back.</p>' + img('guide/rb-main.png', 480, 360, 'The main menu of Rockbox with Files, Database, Resume Playback, Settings, Recording, Playlists, Plugins, System and Shortcuts', cap='The main menu of Rockbox.') + '</div><div class="right7">' + tree((
  ('Files', 'Your folders and songs, one below the other'),
  ('Database', 'The same songs by Artist, Album, Genre, Year and more. Rockbox builds this list the first time you open it.'),
  ('Resume Playback', 'Goes on where you stopped. While a song plays, this row is called Now Playing.'),
  ('Settings', 'Sound Settings, Playback Settings, General Settings, Theme Settings, Recording Settings, Time &amp; Date, Manage Settings'),
  ('Recording', 'Voice recording is not supported yet. <a href="../ipod-classic/#not-yet">Why, and what is planned</a>.'),
  ('Playlists', 'Your own lists'),
  ('Plugins', 'Games, Applications, Demos. Our add-ons <mark>bluetooth</mark>, <mark>wi-fi</mark>, <mark>fm_radio</mark> and <mark>youtube_music</mark> live in Applications. Bluetooth and Wi-Fi add-ons are previews; the Quick Menu (hold Power 0.5 s, or ' + BOTH + ' if opted out) always works on every firmware.'),
  ('System', 'Rockbox Info, Credits, Running Time, Legal Notices'),
  ('Shortcuts', 'Rows you put there yourself, from the context menu'),
)) + '</div>', 'rockbox') +
scene('violet', '<div class="left5"><h2 id="quick-menu">Quick Menu.</h2><p class="big">Hold <strong>Power</strong> for 0.5 s, with or without releasing (or ' + BOTH + ' if opted out in <strong>Advanced</strong>). When opened while locked, an <strong>Unlock</strong> row sits at the top.</p>' + img('guide/qm-menu.png', 480, 360, 'The Quick Menu with FM Radio, USB, Wi-Fi, Bluetooth, Output and Wireless Audio', cap='The Quick Menu.') + '</div><div class="right7">' + tree((
  ('FM Radio', '<strong>Off</strong>, <strong>On</strong> (native iPod/RepriseOS Radio screen), <strong>Alt</strong> (Iridium Classic Radio player), plus <strong>Online Station Info</strong> (IP or city search). Needs 3.5 mm headphones as the antenna; unplugging stops FM.'),
  ('USB', 'Connect now, and the mode for the cable'),
  ('Wi-Fi', 'Find a network and join it'),
  ('Bluetooth', 'Find headphones or a speaker'),
  ('Output', 'Audio Output settings: speaker, cable or Bluetooth'),
  ('Wireless Audio', 'Speakers in your Wi-Fi'),
  ('YouTube Music', 'Search for songs and keep them on the player'),
  ('Get More', 'Games, apps and extensions'),
  ('Restart iPod', 'Starts your firmware again. The music stops.'),
  ('Shut Down iPod', 'To Iridium’s menu'),
  ('Power Off Y2', 'Switches the whole player off'),
  ('Advanced', 'Picture settings, and tools for developers'),
)) + '</div>') +
scene('pink', '<div class="left5"><h2 id="iridium">Iridium.</h2><p class="big">You see this menu when no firmware is running.</p>' + img('guide/ir-home.png', 480, 360, 'Iridium’s menu with Start RepriseOS, Get More, Settings and Power Off Y2', cap='Iridium’s menu.') + '</div><div class="right7">' + tree((
  ('Start RepriseOS', 'Or Start Rockbox&nbsp;6G, or Start iPod Classic: whichever you installed'),
  ('Get More', 'YouTube Music, AirPlay and DLNA, Tweaks. With RepriseOS and iPod classic also Click-wheel Games. With RepriseOS also its Games, Apps and Extensions.'),
  ('Settings', '<b>Wi-Fi</b> and <b>Bluetooth</b>'),
  ('Settings / Software Update', 'New versions of your firmware and of Iridium'),
  ('Settings / iPod Drive', 'Set Up microSD Card, USB, Rebuild Music Library, Erase microSD Card'),
  ('Settings / General', 'Name, Drive Name, Appearance, Keep Screen On, Extra Memory'),
  ('Settings / Help', 'The buttons, explained on the player itself'),
  ('Settings / Reset', 'Set the player up again. It asks first, and it can keep your music.'),
  ('Power Off Y2', 'Switches the whole player off'),
)) + '</div>') +
'''<article class="read">
<h2 id="where">Where is it?</h2>
<p>A slash means: open the first row, then the second one inside it.</p>''' +
table(('You look for', 'RepriseOS and iPod classic', 'Rockbox'), (
  ('Songs by an artist', 'Music / Artists', 'Database / Artist'),
  ('One song by its name', 'Music / Search', 'Database / Search'),
  ('Your own folders', 'Not there. The iPod sorts by artist and album.', 'Files'),
  ('Playlists', 'Music / Playlists', 'Playlists'),
  ('Everything, mixed', 'Shuffle Songs', 'Database / Shuffle Songs'),
  ('Bass and treble', 'Settings / EQ', 'Settings / Sound Settings'),
  ('How long the screen stays lit', 'Settings / Backlight', 'Settings / General Settings / Display / LCD Settings / Backlight'),
  ('How bright the screen light is', 'Settings / Brightness', 'Settings / General Settings / Display / LCD Settings / Brightness'),
  ('Another look', 'RepriseOS: Settings / Appearance', 'Settings / Theme Settings'),
  ('A clock or an alarm', 'Extras / Clocks, Extras / Alarms', 'Plugins / Applications / clock or alarmclock'),
  ('Games', 'Extras / Games', 'Plugins / Games'),
  ('YouTube Music', 'RepriseOS: Extras / YouTube Music. iPod classic: Quick Menu / YouTube Music', 'Plugins / Applications / youtube_music'),
  ('Wi-Fi and Bluetooth', 'Quick Menu (hold Power 0.5 s, or ' + BOTH + ' if opted out)'),
  ('Updates', 'Iridium’s menu: Settings / Software Update'),
  ('Switching off', 'Quick Menu / Power Off Y2'),
)) + '</article>' +
onward('cyan', 'everyday/', 'You know where things are.', 'Now use&nbsp;them.'), head=route('parts'))


def walk(*items, three=False):
    """Numbered steps, each below the real screen it happens on: (file, what is on it, the step)."""
    return '<ol class="shots walk%s">%s</ol>' % (' three' if three else '', ''.join('<li>%s<p>%s</p></li>' % (img('guide/' + f, *size(f), alt), text) for f, alt, text in items))


def trouble(*rows): return '<h3>If it does not work</h3>' + table(('What you see', 'What to do'), rows)


def task(name, colour, h2, story, path, pic=None, only=''):
    """The start of one guide: the moment you need it, the way there in short, one screen. `only`: see scene() in pages.py."""
    return day(name, colour, h2, story, path, img('guide/' + pic[0], *size(pic[0]), pic[1]) if pic else '', only=only)


OPEN_QUICK = 'Hold <strong>Power</strong> for 0.5 s (or press ' + BOTH + ' if you opted out in <strong>Advanced</strong>). '

# YouTube Music in RepriseOS. From the package after 26 December 2026 on it stands in Extras > Apps instead of Extras.
YTM_IPOD = (walk(
    ('os-extras.png', 'Extras in RepriseOS with YouTube Music chosen', 'Open <strong>Extras</strong>, then <strong>YouTube Music</strong>. In newer versions it is one step further in, under <strong>Apps</strong>.'),
    ('os-yt-search.png', 'Search in RepriseOS with an empty field and the letters below', 'Choose <strong>Search</strong>.'),
    ('os-yt-typing.png', 'The letter a in the field, with results behind the letters', 'Turn the wheel to a letter and press Select/OK. ' + key('Play/Pause') + ' opens the signs, ' + key('Next') + ' types a space and ' + key('Previous') + ' deletes. <a href="../controls/#letters">How the letters work.</a>'),
    ('os-yt-results.png', 'Search results for a: Rising Tone chosen, with Refused Song and Déjà Vu (Live) below', 'Turn to the song you want.'),
    ('os-yt-loading.png', 'Rising Tone on the loading page, 394 KB/s and 6 seconds left', 'Press Select/OK. The player shows how much has arrived. The song comes with its cover.')) +
'''<p>When you leave the page with new songs, the player asks <strong>Add the new songs to Music now?</strong> Choose <strong>Add</strong> to put them in Music at once (the player restarts for it) or <strong>Later</strong> to wait for the next start. <strong>Update Library</strong> does the same later.</p>
<h3>Download a whole playlist</h3>
<ol class="steps">
<li>Open <strong>Extras</strong>, then <strong>YouTube Music</strong>, then <strong>Playlists</strong>. <strong>Liked Music</strong> is the first entry. If the player asks you to sign in, it shows a code: type it at <a href="https://www.google.com/device">google.com/device</a> on your phone or computer.</li>
<li>Choose a playlist. The player loads its songs.</li>
<li>The first row of the list is <strong>Download Playlist</strong>. Press Select/OK. The player takes the songs one after another and shows <strong>Song 4 of 12</strong>. Press Menu/Back to stop; the songs that arrived stay.</li>
<li>Songs already on the player are skipped, so the same row fetches only what is new. Songs go to <strong>Music &gt; YTMusic</strong> and the list is saved in <strong>Playlists</strong>.</li>
</ol>
<p>Liked Music doesn’t show every song you liked yet. A repair is built and comes with the next version.</p>
<h3>After a computer sync</h3>
<p>A Mac or iTunes sync can take downloaded songs out of the Music list when they are not in the computer’s library. The files stay in <strong>Music &gt; YTMusic</strong>. Open <strong>YouTube Music</strong>, then <strong>Update Library</strong>, to bring them back. This is a <a href="../progress/#limits">known problem</a>, and so are covers that disappear after Update Library.</p>''')

# Which folder of a theme goes where. Drawn, because the folders are on the computer and not on the player.
FOLDERS = '''<svg class="folders" viewBox="0 0 640 440" role="img" aria-labelledby="folders-name">
<title id="folders-name">Inside the theme’s folder .rockbox are the folders themes, wps, icons, fonts and backdrops. What is in each of them goes into the folder of the same name inside .rockbox on the player. Everything else there stays as it is.</title>
<text x="6" y="28">The theme</text><text x="370" y="28">The player</text>
<path class="folder" d="M6 64a14 14 0 0 1 14-14h76l18 20h142a14 14 0 0 1 14 14v258a14 14 0 0 1-14 14H20a14 14 0 0 1-14-14zM370 64a14 14 0 0 1 14-14h76l18 20h142a14 14 0 0 1 14 14v336a14 14 0 0 1-14 14H384a14 14 0 0 1-14-14z"/>
<g class="in-folder"><text x="26" y="112">.rockbox</text><text x="390" y="112">.rockbox</text></g>
<g class="in-folder sub">%s<text x="414" y="396">all the rest stays</text></g>
<path class="arrow" d="%s"/>
</svg>''' % (''.join('<text x="50" y="%d">%s</text><text x="414" y="%d">%s</text>' % (y, n, y, n) for y, n in zip(range(158, 343, 46), ('themes', 'wps', 'icons', 'fonts', 'backdrops'))),
             ''.join('M282 %dh50v-10l26 14-26 14v-10h-50z' % (y - 14) for y in range(158, 343, 46)))

page('everyday/', 'Everyday tasks on the Y2, step by step with pictures', 'Play a song, make a playlist, copy music from a computer, join a Wi-Fi network, get a song from YouTube Music, connect Bluetooth headphones and install a Rockbox theme on the Innioasis Y2.', 'cyan',
lead('Show me&nbsp;how.', 'Seven things people do with a player, one step after the other, with a picture of the screen. The networks, headphones and playlists in the pictures are made up.', y2('guide/os-playing.png', 480, 360, 'A song playing in RepriseOS'),
     go=pick('', lambda s: '?firmware=%s#play' % s)) +
scene('night', '''<h2>What do you want to&nbsp;do?</h2>
<ul class="hosts pick long"><li><a href="#play">Play a song</a></li><li><a href="#playlist">Make a playlist</a></li><li><a href="#computer">Copy music from a computer</a></li><li><a href="#wi-fi">Join a Wi-Fi network</a></li><li><a href="#youtube-music">Get a song from YouTube Music</a></li><li><a href="#bluetooth">Connect Bluetooth headphones</a></li><li data-for="rockbox"><a href="#theme">Give Rockbox a new look</a></li></ul>''') +

task('play', 'lime', 'Play a&nbsp;song.', 'The train leaves in two minutes, and you know exactly which song you want.', ('Music', 'Artists', 'the artist', 'the song'), ('os-coverflow.png', 'Cover Flow in RepriseOS: record covers side by side')) +
'''<article class="read" data-poster="lime">
<div data-for="ipod"><h3>RepriseOS and iPod classic</h3>''' +
walk(('os-music.png', 'The Music menu in RepriseOS, Artists chosen', 'Open <strong>Music</strong>, then <strong>Artists</strong>. Turn the wheel to move, press Select/OK to open.'),
     ('os-artists.png', 'A list of artists, Antonio Vivaldi chosen', 'Turn to the artist. Press Select/OK.'),
     ('os-songs.png', 'Four songs by this artist, Spring chosen', 'Turn to the song. Press Select/OK.'),
     ('os-playing.png', 'The song Spring on the Now Playing screen, with its cover', 'It plays. The wheel is the volume now.')) +
'''<p>You would rather look at covers? Open <strong>Cover Flow</strong> in Music. You only remember part of the name? <strong>Search</strong> is the last line of the same menu.</p>
</div><div data-for="rockbox"><h3>Rockbox</h3>''' +
walk(('rb-files.png', 'The Files screen in Rockbox, the folder Music chosen', 'Open <strong>Files</strong>, then the folder <strong>Music</strong>.'),
     ('rb-folder.png', 'One folder for each artist, Scott Joplin chosen', 'Open the folder of the artist, then the one of the album.'),
     ('rb-songs.png', 'Three songs in the folder Ragtime, The Entertainer chosen', 'Turn to the song. Press Select/OK.'),
     ('rb-playing.png', 'Rockbox plays The Entertainer: cover, names and time', 'It plays. The wheel is the volume now. Select/OK takes you back to the list.')) +
'''<p>Rockbox can also list your songs by artist and album. Open <strong>Database</strong> in the main menu. The first time, it asks whether it may read all your songs. Press Select/OK and give it some time.</p>''' +
'</div>' + trouble(('There are no songs', 'Nothing is on the card yet. <a href="#computer">Copy music from a computer</a> first. In Rockbox, look into the other folders in Files too.'),
        ('It plays, and you hear nothing', 'Turn the wheel clockwise. If that changes nothing, open the Quick Menu, choose <strong>Output</strong>, and pick Speaker or Wired headphones.'),
        ('The wheel does nothing', 'Hold is on. Press <kbd>Power</kbd> once.')) +
'''</article>''' +

task('playlist', 'pink', 'Make a&nbsp;playlist.', 'Saturday, the kitchen is full of people, and nobody wants to pick the next song all evening.', ('a song', 'long press on Select/OK', 'Add to On-The-Go'), ('os-playlists.png', 'Playlists in RepriseOS: Genius, Kitchen, Sunday Morning and On-The-Go')) +
'''<article class="read" data-poster="pink">
<div data-for="ipod"><h3>RepriseOS and iPod classic</h3>
<p>One list can be filled on the player itself. It is called <span class="nb">On-The-Go</span>.</p>''' +
walk(('os-otg-add.png', 'The small menu for a song, Add to On-The-Go chosen', 'Turn to a song and keep Select/OK down for a second. Choose <strong>Add to On-The-Go</strong>.'),
     ('os-otg-lists.png', 'The list of playlists, On-The-Go with 2 songs chosen', 'Do this with every song you want. Then open <strong>Music</strong>, <strong>Playlists</strong>, <strong>On-The-Go</strong>.'),
     ('os-otg-save.png', 'On-The-Go: Save Playlist, Clear Playlist, and below them the songs Spring and Summer', 'Choose a song to start. <strong>Save Playlist</strong> keeps the list under a name of its own.'), three=True) +
'''</div><div data-for="rockbox"><h3>Rockbox</h3>''' +
walk(('rb-context-file.png', 'The context menu for a song in Rockbox, Add to Playlist chosen', 'Turn to a song in Files and keep Select/OK down for a second. Choose <strong>Add to Playlist</strong>.'),
     ('rb-pl-new.png', 'Two lines: Add to Existing Playlist and Add to New Playlist', 'For the first song choose <strong>Add to New Playlist</strong>. For all others <strong>Add to Existing Playlist</strong>.'),
     ('rb-pl-name.png', 'Letters to choose from, and the name Playlist 1 above them', 'Change the name or leave it. ' + key('Play/Pause') + ' means done. <a href="../controls/#letters">How the letters work.</a>'),
     ('rb-pl-list.png', 'The Playlists screen in Rockbox: Kitchen, Playlist 1 and Sunday Morning', 'Your lists are in the main menu under <strong>Playlists</strong>.')) +
'</div>' + trouble(('The song plays and no menu opens', 'The press was too short. Keep Select/OK down until the menu is there.'),
        ('Rockbox makes a new list for every song', 'From the second song on, choose <strong>Add to Existing Playlist</strong>, then your list.')) +
'''</article>''' +

task('computer', 'cyan', 'Copy music from a&nbsp;computer.', 'Sunday evening. Twenty years of music are on the laptop, and the player is still empty.', ('Plug in', 'choose music', 'Apply', 'Eject'), ('qm-usb-row.png', 'The Quick Menu, USB chosen')) +
'''<article class="read" data-poster="cyan">
<div data-for="ipod"><h3>RepriseOS and iPod classic</h3>
<p>Your computer sees an iPod. These three screens tell you when to wait and when to unplug.</p>
<ol class="places wide">''' +
place('os-connected.png', 'The player’s screen: Connected. Eject before disconnecting', 'Connected', 'The cable is in, and the computer shows your iPod.', 'h4') +
'<li class="hop"><p>Choose your music and press Apply</p></li>' +
place('os-syncing.png', 'The player’s screen: Synchronizing. Do not disconnect', 'Synchronizing', 'Songs are on their way. Leave the cable in.', 'h4') +
'<li class="hop"><p>Eject the iPod on the computer</p></li>' +
'<li>' + img('y2-connected.png', 480, 360, 'The player’s screen: OK to Disconnect') + '<h4>OK to Disconnect</h4><p>Now pull the cable.</p></li>' +
'''</ol>
<p>On a Mac you do this in Finder with the Music app, on Windows in iTunes or Apple Music with Apple Devices, and on Linux in Rhythmbox. <a href="../sync/">Your music</a> has the steps for each computer.</p>
<p>''' + ('' if works('Copy a whole library at once') else 'Start with a few albums. A very big copy stopped halfway once. ') + '''<a href="../progress/">What works so far</a> says which computers we have tried.</p>
</div><div data-for="rockbox"><h3>Rockbox</h3>
<p>Rockbox needs no music program. The player is a disk, and you copy your folders to it.</p>
<ol class="steps">
<li>Plug the player in. It appears on the computer like a memory stick.</li>
<li>Copy your folders into its folder <strong>Music</strong>.</li>
<li>Eject the disk on the computer. Then pull the cable.</li>
<li>Find the songs in <strong>Files</strong>, <strong>Music</strong>.</li>
</ol>
''' +
'</div>' + trouble(('The computer shows nothing', 'Open the Quick Menu, choose <strong>USB</strong>, then <strong>Connect now</strong>. If nothing happens, try another cable. Some only charge.'),
        ('The transfer feels slow', 'Switch to <strong>Alternative USB mode</strong> in the Quick Menu, under USB. <a href="../troubleshooting/usb/">How to switch, and what to expect</a>.'),
        ('Songs you downloaded on the player are gone', 'A computer removes what it does not know when it copies for the first time. This is a <a href="../progress/#limits">known problem</a>. Copy from the computer first, download afterwards.'),
        ('You pulled the cable too early', 'Plug it in again, let the computer finish, and eject this time.')) +
'''</article>''' +

task('wi-fi', 'violet', 'Join a <span class="nb">Wi-Fi network.</span>', 'You are at a friend’s place, and the password is on a note on the fridge.', ('Hold Power 0.5 s', 'Wi-Fi', 'Find Networks', 'the network'), ('qm-wf-typed.png', 'The password page with eight stars, and letters to choose from below')) +
'''<article class="read" data-poster="violet">
<h3>The same with every firmware</h3>''' +
walk(('qm-wifi-row.png', 'The Quick Menu, Wi-Fi chosen', OPEN_QUICK + 'Choose <strong>Wi-Fi</strong>.'),
     ('qm-wf-find.png', 'The Wi-Fi page, Find Networks chosen', 'Choose <strong>Find Networks</strong>.'),
     ('qm-wf-found.png', 'Three networks were found, My Network is chosen and says Locked', 'Choose yours. Locked means that it has a password.'),
     ('qm-wf-password.png', 'An empty password line and the letters a to k', 'Turn to a letter, press Select/OK. ' + key('Play/Pause') + ' switches to capitals, numbers and signs. ' + key('Previous') + ' deletes. ' + key('Next') + ' means done.'),
     ('qm-wf-connected.png', 'The page says Connected', 'You are in. The player remembers this network.'), three=True) +
'''<div data-for="rockbox"><h3>Rockbox has its own page too</h3>
<p>It looks like the rest of Rockbox and does the same. <strong>The Wi-Fi and Bluetooth Rockbox add-ons are previews</strong> and are not in every build yet. The Quick Menu (hold Power 0.5 s, or ''' + BOTH + ''' if opted out) always works on every firmware.</p>''' +
walk(('rb-wifi-start.png', 'The Wi-Fi page in Rockbox, Scan Networks chosen', 'Open <strong>Plugins</strong>, <strong>Applications</strong>, <strong>wi-fi</strong>. Choose <strong>Scan Networks</strong>.'),
     ('rb-wifi-networks.png', 'Three networks with their strength, My Network chosen', 'Choose yours. Lock means that it has a password.'),
     ('rb-wifi-keyboard.png', 'Rockbox’s letters', 'Type the password. ' + key('Play/Pause') + ' means done. <a href="../controls/#letters">How the letters work.</a>'),
     ('rb-wifi-connected.png', 'My Network says Connected', 'Connected.')) +
'</div>' + trouble(('Your network is not in the list', 'Go closer to the router and choose Find Networks again.'),
        ('The password is not accepted', 'Look at capitals and signs. They are on the other sets of letters.'),
        ('A hotel or café asks you to open a web page first', 'The player cannot show that page. Use the hotspot of your phone.')) +
'''<p>Wi-Fi uses battery. The first line of the same page switches it off.</p>
</article>''' +

task('youtube-music', 'orange', 'Get a song from YouTube&nbsp;Music.', 'The tune from last night’s film will not leave your head, and it is not on the player.', ('Search', 'a name', 'the song', 'Select/OK'), ('qm-ytm-row.png', 'The Quick Menu, YouTube Music chosen')) +
'''<article class="read" data-poster="orange">
<p>The player has to be on <a href="#wi-fi">Wi-Fi</a> for this. Once the song is on the player, it plays without.</p>
<div data-for="ipod"><h3>RepriseOS and iPod classic</h3>''' +
(YTM_IPOD or '<p>RepriseOS has YouTube Music in <strong>Extras</strong>. With iPod classic it is in the Quick Menu.</p>') +
'''</div><div data-for="rockbox"><h3>Rockbox</h3>''' +
walk(('rb-applications.png', 'Plugins in Rockbox, Applications chosen', 'Open <strong>Plugins</strong>, then <strong>Applications</strong>.'),
     ('rb-yt-row.png', 'The end of the list, youtube_music chosen', '<strong>youtube_music</strong> is the last line. Press Select/OK.'),
     ('rb-yt-start.png', 'YouTube Music in Rockbox, Search chosen', 'Choose <strong>Search</strong>. It works without an account.'),
     ('rb-yt-typed.png', 'The word joplin above Rockbox’s letters', 'Type a name. ' + key('Play/Pause') + ' means done. <a href="../controls/#letters">How the letters work.</a>'),
     ('rb-yt-results.png', 'Four songs were found, The Entertainer chosen', 'Choose a song.'),
     ('rb-yt-ask.png', 'The question: Download The Entertainer? Select is yes', 'Press Select/OK for yes.'),
     ('rb-yt-progress.png', 'A bar with the word Downloading', 'The bar shows how much has arrived. Then you are back in the list and can take the next song.'),
     ('rb-yt-folder.png', 'The folder YTMusic with the new song', 'Your songs are in <strong>Files</strong>, <strong>Music</strong>, <strong>YTMusic</strong>.')) +
'''<p><strong>Liked Music</strong> and <strong>Playlists</strong> are your own lists, so they need your account. Choose <strong>Account</strong>. The player shows a code. Type it at <a href="https://www.google.com/device">google.com/device</a> on your phone.</p>
<p>In a playlist, choose each song you want and confirm <strong>Download ...?</strong>. Rockbox downloads one song at a time. If a computer sync later removes the songs from the database, they are still in <strong>Files &gt; Music &gt; YTMusic</strong>; choose <strong>Settings &gt; General Settings &gt; Database &gt; Update Now</strong> to list them again.</p>''' +
'</div>' + trouble(('Nothing is found', 'Check the <a href="#wi-fi">Wi-Fi</a>. Then try fewer words, for example only the name of the song.'),
        ('A song will not download', 'YouTube turns some songs down. Take another version of it from the list.'),
        ('Rockbox’s Database does not show the new song', 'Open <strong>Settings</strong>, <strong>General Settings</strong>, <strong>Database</strong>, and choose <strong>Update Now</strong>.')) +
'''</article>''' +

task('bluetooth', 'yellow', 'Connect Bluetooth headphones.', 'The washing-up is waiting, and the speaker on the kitchen shelf has no cable either.', ('Hold Power 0.5 s', 'Bluetooth', 'Find Devices', 'Connect'), ('qm-output.png', 'Music plays on: Automatic, Speaker, Wired headphones, Kitchen Speaker')) +
'''<article class="read" data-poster="yellow">''' +
warn('Bluetooth', '<strong>Bluetooth has a known problem today.</strong> After some starts of the player it does not switch on. Switch the player off and on again, then try once more.') +
'''<h3>The same with every firmware</h3>''' +
walk(('qm-bluetooth-row.png', 'The Quick Menu, Bluetooth chosen', OPEN_QUICK + 'Choose <strong>Bluetooth</strong>.'),
     ('qm-bt-find.png', 'The Bluetooth page, Find Devices chosen', 'Make your headphones or speaker ready for pairing. On most you keep the power button down until a light blinks. Then choose <strong>Find Devices</strong>.'),
     ('qm-bt-searching.png', 'The page says Searching. Put your headphones in pairing mode', 'The player looks around for a moment.'),
     ('qm-bt-found.png', 'Kitchen Speaker and My Headphones in the list, My Headphones chosen', 'Choose yours.'),
     ('qm-bt-connect.png', 'One line: Connect and play here', 'Choose <strong>Connect and play here</strong>.'),
     ('qm-bt-connected.png', 'The page says Connected. Music now plays through this device', 'Done. Your music plays there now.'), three=True) +
'''<div data-for="rockbox"><h3>Rockbox has its own page too</h3>
<p><strong>The Bluetooth and Wi-Fi Rockbox add-ons are previews</strong> and are not in every build yet. The Quick Menu (hold Power 0.5 s, or ''' + BOTH + ''' if opted out) always works on every firmware.</p>''' +
walk(('rb-bt-row.png', 'Applications in Rockbox, bluetooth chosen', 'Open <strong>Plugins</strong>, <strong>Applications</strong>, <strong>bluetooth</strong>.'),
     ('rb-bt-list.png', 'The Bluetooth page in Rockbox, Scan for Devices chosen', 'Choose <strong>Scan for Devices</strong>.'),
     ('rb-bt-pair.png', 'Two lines for My Headphones: Pair and Connect, Cancel', 'Choose your headphones, then <strong>Pair &amp; Connect</strong>.'),
     ('rb-bt-connected.png', 'My Headphones says Connected', 'Connected.')) +
'''</div><h3>Back to the cable or the speaker</h3>
<p>Open the Quick Menu and choose <strong>Output</strong>. Pick Speaker or Wired headphones.</p>''' +
trouble(('Bluetooth stays off', 'Choose <strong>Power Off Y2</strong> in the Quick Menu, switch the player on again and try once more.'),
        ('Your headphones are not in the list', 'Your phone may be holding on to them. Switch Bluetooth off on the phone and choose Find Devices again.'),
        ('Connected, but the player’s own speaker plays', 'Open the Quick Menu, choose <strong>Output</strong>, then your headphones.')) +
'''</article>''' +

task('theme', 'night', 'Give Rockbox a new&nbsp;look.', 'It is raining, nobody needs you, and the player could do with new clothes.', ('Settings', 'Theme Settings', 'Browse Theme Files', 'the theme'), ('rb-theme-playing.png', 'Rockbox in turquoise and black, with the cover of the song on the right'), 'rockbox') +
'''<article class="read" data-for="rockbox">
<p>People draw themes for Rockbox and share them at <a href="https://themes.rockbox.org/index.php?target=ipod6g">themes.rockbox.org</a>. The ones for the iPod classic (6G) fit the Y2.</p>
<h3>On the computer</h3>''' + '''
<ol class="steps">
<li>Download a theme. You get a zip file. Unzip it.</li>
<li>Inside is a folder called <code>.rockbox</code>. A Mac and Linux hide names that start with a dot. On a Mac, press Command, Shift and the full stop together to see them. On Linux, press Ctrl and H.</li>
<li>Plug the player in and open its disk. It has a folder <code>.rockbox</code> as well.</li>
<li>Open both. Copy what is in each folder of the theme into the folder of the same name on the player.</li>
<li>Eject the disk, then pull the cable.</li>
</ol>
''' + FOLDERS + '''
<p><strong>Copy into the folders, never over them.</strong> Rockbox itself is in there. If a Mac asks whether to replace a folder, choose Stop.</p>
<h3>On the player</h3>''' +
walk(('rb-theme-row.png', 'Settings in Rockbox, Theme Settings chosen', 'Open <strong>Settings</strong>, then <strong>Theme Settings</strong>.'),
     ('rb-theme-browse.png', 'Theme Settings, Browse Theme Files chosen', 'Choose <strong>Browse Theme Files</strong>.'),
     ('rb-theme-list.png', 'Four themes, Themify_2 chosen', 'Choose your theme.'),
     ('rb-theme-new.png', 'Rockbox’s main menu in turquoise and black, with date and volume beside it', 'Rockbox puts it on at once. This one is Themify&nbsp;2 by Dook.')) +
'''<p>Our pages for Bluetooth, Wi-Fi and YouTube Music wear the theme too.</p>''' +
shots(('rb-look-theme.png', 'The Bluetooth page in Rockbox, turquoise on dark blue', 'Bluetooth in Themify&nbsp;2.'),
      ('rb-look-theme-wifi.png', 'The Wi-Fi page in the same colours, with three networks', 'Wi-Fi in Themify&nbsp;2.')) +
trouble(('The unzipped folder looks empty', 'Its <code>.rockbox</code> folder is hidden. Show hidden files, as in step 2.'),
        ('The theme is not in the list', 'The file that ends in <code>.cfg</code> is in the wrong place. It belongs in <code>themes</code>, inside <code>.rockbox</code>.'),
        ('Pictures or letters are missing', 'Copy the theme’s <code>wps</code>, <code>icons</code>, <code>fonts</code> and <code>backdrops</code> once more.'),
        ('You want the old look back', 'Choose <strong>cabbiev2</strong> in the same list.')) +
'''</article>''' +
onward('orange', 'examples/', 'You know the steps.', 'See a whole day with&nbsp;it.'), head=route('parts'))

# ---- Games: the two shelves of Get More, and what to press -----------------
page('games/', 'Games on the Y2: click-wheel games and RepriseOS games', 'How to find, install and play click-wheel games from the Click Wheel Games Preservation Project and RepriseOS games on the Innioasis Y2, and what to do when one does not start.', 'violet',
lead('Games, back on the&nbsp;wheel.', 'Two kinds of game run in RepriseOS: old click-wheel games saved from the store, and new games written for RepriseOS. Both are installed from Wi-Fi with <strong>Get More...</strong> and appear in the Games menu.', img('game-bejeweled.png', 480, 360, 'Bejeweled on the iPod: a full board, one red gem selected')) +
scene('night', '<h2>Where the games&nbsp;come&nbsp;from.</h2><div class="left5">' + img('game-list.png', 480, 360, 'The Games menu with Bejeweled, Bounce, Doom and iPod Quiz') + '</div><div class="right7"><p><strong>Click-wheel Games</strong> are the classic iPod games, kept alive by the Click Wheel Games Preservation Project. You need to own a lawful copy of a game to play it.</p><p><strong>RepriseOS Games</strong> are free games written for RepriseOS, such as 2048.</p><p>Both live under <strong>Extras &gt; Games</strong> once installed.</p></div>') +
'''<article class="read">
<h2>Install a game with Get More</h2>
<p>The player needs Wi-Fi. Join a network first: open <strong>Extras &gt; Get More...</strong>, or the Quick Menu, Wi-Fi page, or <strong>Settings &gt; Wi-Fi</strong>.</p>
<ol class="steps">
<li>Open <strong>Extras</strong>, then <strong>Get More...</strong>.</li>
<li>Choose <strong>Click-wheel Games</strong> for the preserved games or <strong>RepriseOS Games</strong> for the new ones.</li>
<li>Turn to a game and press Select/OK. Its page shows its version, author, description, size and what it needs.</li>
<li>Press Select/OK on <strong>Install</strong>. A bar shows the download. Stay on Wi-Fi until it ends.</li>
<li>Leave the list with Menu/Back. The player offers <strong>Restart to Finish</strong>. Press Select/OK; it restarts, applies the game and refreshes the library.</li>
<li>Open <strong>Extras &gt; Games</strong> and choose the game. It plays with the wheel and Select/OK; the game shows what each button does.</li>
</ol>''' +
strip([('extras-item.png', 480, 360, 'An item’s page in Get More with its description, size and what it needs', 'The item page.'),
       ('extras-progress.png', 480, 360, 'A download bar filling in Get More', 'While it downloads.'),
       ('extras-restart-confirm.png', 480, 360, 'The player asks before it restarts to finish', 'When it is ready.')]) +
'''<h2>Remove a game</h2>
<p>Open <strong>Extras &gt; Get More...</strong>, choose the same category, turn to the installed game and press Select/OK. Choose <strong>Remove</strong>, then restart to finish.</p>
<h2>If a game does not work</h2>''' +
trouble(('Music sounds like static after a game', 'This is a <a href="../progress/#limits">known problem</a> of Spore Origins and Asphalt 4. Open the Quick Menu, choose <strong>Restart iPod</strong>, and the music is back.'),
        ('A game does not start', 'Peggle, Bejeweled, Vortex, PAC-MAN, Pirates of the Caribbean, Asphalt 4 and Spore Origins have run on the Y2. Nobody has tried them all. If yours stays black, choose <strong>Restart iPod</strong> in the Quick Menu.'),
        ('The list is empty or the download stops', 'Check Wi-Fi and try again. Free some space on the card if it is full.'),
        ('The game is not in Extras &gt; Games', 'It is installed only after the restart the player asks for. Finish that restart.')) +
'''<p><a href="clickwheel/">Browse the Click Wheel Games Preservation Project archive</a> to see every game in the repository with its own icon, launching artwork, developer, version and download link.</p>
<p class="small">Every game name, picture and character belongs to its owner. Click-wheel games come from public archival sources, and you must own a copy lawfully to play them. The Iridium and vPod developers take no responsibility for use that goes against the terms on which a game was sold.</p>
</article>''' +
onward('violet', 'repriseos/', 'You have games on it.', 'What else RepriseOS&nbsp;adds.'))

# ---- Troubleshooting: the general help area, and slow USB transfers ----------
page('troubleshooting/usb/', 'Slow USB transfers: switch to Alternative USB mode on the Y2', 'Why Default USB transfers can be slow on the Innioasis Y2, how to switch to Alternative USB mode in the Quick Menu, and what to expect from it today.', 'yellow',
lead('Slow transfers? Change the&nbsp;answer.', 'In <strong>Default</strong> mode the iPod’s own software answers your computer. If a sync crawls or the computer will not mount the iPod, switch to <strong>Alternative USB mode</strong>: the iPod asks <strong>Charge</strong> or <strong>Sync</strong>, and on Sync Iridium answers with the same drive and the same name.',
     y2('guide/qm-usb-row.png', 480, 360, 'The Quick Menu with USB chosen', '../../assets/')) +
'''<article class="read">
''' + emulator_note() + '''
<h2 id="why">Why Default can feel&nbsp;slow</h2>
<p>An iPod classic was never a fast USB drive. In <strong>Default</strong> mode its own software handles every command your computer sends over the cable. That is the real iPod behaviour, and it is the mode Finder, iTunes, Apple Devices and Rhythmbox expect when they sync.</p>
<p>If a big sync takes far longer than you expect, or the computer cannot open the iPod, you have another way in: <strong>Alternative USB mode</strong>. Iridium, the Linux system on the Y2, presents the same iPod drive and serial number to the computer directly. When you choose Sync, the iPod pauses and the computer mounts the drive as a disk.</p>
<h2 id="switch">Switch to Alternative USB mode</h2>
<ol class="steps">
<li>Hold <strong>Power</strong> for 0.5 seconds, with or without releasing (or press <strong>Menu/Back</strong> and <strong>Select/OK</strong> if you opted out in <strong>Advanced</strong>). The Quick Menu opens.</li>
<li>Turn the wheel to <strong>USB</strong> and press Select/OK.</li>
<li>Choose <strong>Mode</strong>, then <strong>Alternative</strong>.</li>
<li>Connect the cable if it is not in already. If the computer was already on the cable and missed it, choose <strong>Connect now</strong> in the same USB menu.</li>
</ol>
<p>On <strong>Iridium Full</strong>, the same switch is under <strong>Settings &gt; vPod Drive &gt; USB</strong>.</p>
<h2 id="prompt">Charge or Sync inside the&nbsp;iPod</h2>
<p>With <strong>Alternative</strong> chosen, a computer on the cable asks the iPod itself. In RepriseOS, our bundled USB extension shows a <strong>USB</strong> screen with the same slider toolbar: <strong>Charge</strong> only tops up the battery and leaves the iPod running, and <strong>Sync</strong> pauses it so the computer can mount the drive. <strong>Menu/Back</strong> chooses Charge.</p>
<p>On Rockbox, open <strong>Plugins &gt; Applications &gt; USB Connect</strong> before you plug in. It shows the same choice with <strong>Connect</strong> and <strong>Charge</strong>. A guest without the prompt still enters disk mode by itself after a short wait.</p>
<h2 id="expect">What to expect</h2>
<p>Your computer sees the same iPod. Copy or sync as usual, then eject on the computer before you pull the cable. When you want the iPod running normally again, open <strong>Quick Menu &gt; USB &gt; Mode</strong> and switch back to <strong>Default</strong>.</p>
''' + warn('Alternative USB mode', '<strong>Alternative USB mode only works in part today.</strong> In the latest test on a Y2 a Mac wrote and ejected the drive once mounted, though it did not mount automatically, and Windows and replugging have not been checked yet. If your computer does not mount it or it behaves oddly, switch back to <strong>Default</strong> and use the steps for your computer on the <a href="../../sync/">Your music</a> page.', '../../') + '''
<h2 id="rockbox">Rockbox, PodBox and RockPod</h2>
<p>On Rockbox and its forks there is no library sync: the player is a disk, and you copy folders onto it. The same <strong>Quick Menu &gt; USB</strong> menu holds the mode switch.</p>
<h2 id="still">Still slow, or still not&nbsp;seen?</h2>
<p>Try another cable: many cables carry power only and never data. Try another USB port, and avoid a hub if you can. On a Mac, look for the iPod in a Finder window; on Windows, in File Explorer or Apple Devices; on Linux, in your file manager.</p>
<p>The <a href="../">troubleshooting page</a> covers the computer, Wi-Fi, Bluetooth, charging and startup problems. <a href="../../progress/#limits">Known problems today</a> says when Alternative USB mode is repaired.</p>
</article>''' +
onward('cyan', '../../sync/', 'Back to the computer.', 'Your music'))

page('troubleshooting/', 'Troubleshooting: slow transfers, the computer, Wi-Fi, Bluetooth and startup', 'What to try when the Innioasis Y2 does not do what you expect: slow USB transfers, a computer that does not see the player, Wi-Fi, Bluetooth, charging, startup and where to get help.', 'cyan',
lead('Something is&nbsp;stuck.', 'Most of the small problems have a short answer. Find what you see, try the steps, and ask us if it still will not go.',
     y2('iridium-dark-quickmenu.png', 480, 360, 'The Quick Menu', '../assets/')) +
'''<article class="read">
<ul class="hosts pick long"><li><a href="#usb">Slow transfers on the cable</a></li><li><a href="#computer">The computer does not see the player</a></li><li><a href="#start">It will not start</a></li><li><a href="#wifi">Wi-Fi</a></li><li><a href="#bluetooth">Bluetooth</a></li><li><a href="#charging">Charging and battery</a></li><li><a href="#card">The memory card</a></li><li><a href="#music">Music, games and films</a></li><li><a href="#help">Ask for help</a></li></ul>
''' + emulator_note() + '''
<h2 id="usb">Slow music transfers on the cable</h2>
''' + usb_slow('../') + '''
<p>The iPod asks <strong>Charge</strong> or <strong>Sync</strong>, and Iridium hands the same drive to the computer directly on Sync, so try it when Default feels slow. On Rockbox, open <strong>Plugins &gt; Applications &gt; USB Connect</strong> before you plug in. <a href="usb/">Everything about slow transfers and Alternative USB mode</a>.</p>
''' + warn('Alternative USB mode', '<strong>Alternative USB mode only works in part today.</strong> Automatic mounting, replugging and Windows still need a check on a Y2. If it does not mount or behave cleanly for you, switch back to Default. <a href="usb/">Slow USB transfers and Alternative USB mode</a> has the full steps.', '../') + '''
<h2 id="computer">The computer does not see the player</h2>
<ol class="steps">
<li><strong>Unlock the controls.</strong> Look for the padlock in the status bar. If Hold is on, a short press of <strong>Power</strong> on a lit screen turns it off. On a dark screen, press Power once to wake the screen, then press it again to unlock the controls.</li>
<li><strong>Wake the cable.</strong> Open the Quick Menu (hold Power 0.5 s, or Menu/Back + Select/OK if opted out), choose <strong>USB</strong>, then <strong>Connect now</strong>.</li>
<li><strong>Try another cable.</strong> Many cables only carry power and never data. Try another USB port too.</li>
<li><strong>Switch to Alternative USB mode.</strong> In the same USB menu, choose <strong>Mode</strong>, then <strong>Alternative</strong>. <a href="usb/">How to switch, and what to expect</a>.</li>
<li><strong>Eject before you unplug.</strong> A pulled cable can leave the computer waiting. Plug it back in, choose <strong>Connect now</strong>, and eject properly this time.</li>
</ol>
<h2 id="start">It will not start, or has stopped&nbsp;answering</h2>
<p>To switch the Y2 on from off, hold <strong>Power</strong> for about 1.5 seconds. A shorter press does nothing.</p>
<ol class="steps">
<li><strong>Restart the iPod.</strong> Open the Quick Menu (hold Power 0.5 s, or Menu/Back + Select/OK if opted out), choose <strong>Restart iPod</strong>, and let it restart. Your music is untouched.</li>
<li><strong>Restart the Y2.</strong> Hold Power for about 10 seconds. Then hold Power for about 1.5 seconds to start it.</li>
<li><strong>Check the card.</strong> A loose card can stop the player from starting. Hold Power for 10 seconds to switch off, check that the microSD card is pushed in all the way, then hold Power for about 1.5 seconds to start it again.</li>
</ol>
<h2 id="wifi">Wi-Fi</h2>
<p>Open the Quick Menu, choose <strong>Wi-Fi</strong>, and pick <strong>Choose a Network</strong>. Turn the wheel to each letter; <strong>Play</strong> switches between lowercase, capitals, numbers and symbols, <strong>Previous</strong> deletes a letter, and <strong>Next</strong> finishes. You can skip Wi-Fi and connect later. <a href="../everyday/#wi-fi">Wi-Fi with pictures</a>.</p>
<h2 id="bluetooth">Bluetooth</h2>
<p>The Bluetooth add-on is still a preview and does not always switch on or find earphones. If your earphones are missing, your phone may be holding on to them: switch Bluetooth off on the phone and choose <strong>Find Devices</strong> again. If sound still comes from the Y2, open the Quick Menu, choose <strong>Output</strong>, and pick your headphones or speaker.</p>
<p>The Y2’s own speaker stays silent today. Use earphones or a Bluetooth speaker. <a href="../progress/#limits">Known problems today</a> has the current list.</p>
<h2 id="charging">Charging and battery</h2>
<p>Charge the Y2 from a wall plug or from a computer’s cable. A normal charge takes a while, and the Y2 can be used while it charges.</p>
<h2 id="card">The memory card and the first&nbsp;start</h2>
<p>A new card is erased when the player sets it up, so copy anything you want to keep off it first. Insert the card last, after installing the firmware and starting the player. Cards of any size, including large 128 GB+ cards, are supported; cards over 2 TiB use GPT with the vPod side capped at 2 TiB. An existing vPod card is kept as it is.</p>
<p>To run the first-start questions again, open Iridium’s Settings, then Reset. <strong>Set up again</strong> keeps your music; <strong>Erase microSD Card</strong> does not.</p>
<h2 id="music">Music, games and films</h2>
<ul>
<li><strong>Music sounds like static after a game.</strong> This is a known problem of Spore Origins and Asphalt 4. Open the Quick Menu and choose <strong>Restart iPod</strong>.</li>
<li><strong>Album covers are missing after YouTube Music loads the library.</strong> <a href="../progress/#limits">Known problems today</a> lists it.</li>
<li><strong>Films stutter in RepriseOS.</strong> The Linux decoder setting is on by default under Iridium’s Settings, Video, and Quick Menu, Advanced, Video playback on Linux; it is <a href="../progress/">not checked on the Y2 yet</a>. Rockbox and RockPod play MPEG films smoothly today. Jumping inside a film is not confirmed yet.</li>
<li><strong>A game will not start or download.</strong> Check Wi-Fi and free space, restart the iPod, and try again. <a href="../games/">Games</a> has the install steps.</li>
</ul>
<h2 id="help">Ask for&nbsp;help</h2>
<p>When you write to us, say which firmware and version you have, what you pressed, and what happened. A photo of the screen helps. <a href="../progress/#limits">Known problems today</a> is the short list of what is already being fixed.</p>
<p><a class="go" href="https://discord.gg/zHrT2zrcek">Join the Discord</a> <a class="go" href="https://github.com/ryan-specter/y2linux-vpod/issues/new">Open an issue</a></p>
<h2 id="more">More help</h2>
<p><a href="../sync/">Your music</a> and <a href="usb/">Slow USB transfers</a> cover the cable. <a href="../guide/repriseos/">Getting started with RepriseOS</a>, <a href="../controls/">Every button</a> and <a href="../finding-your-way/">Finding your way</a> cover the basics. <a href="../guide/rockbox/">Getting started with Rockbox</a> is for Rockbox, PodBox and RockPod.</p>
</article>''' +
onward('yellow', './usb/', 'Sync feels slow?', 'Alternative USB mode'))


# ---- Click Wheel Games Preservation Project archive ------------------------
import clickwheel
clickwheel.add_page(page, lead, img, onward, route)

# ---- Downloads and resources -------------------------------------------------
import downloads
page('downloads/', 'Downloads and resources: firmware packages, game zips, release files and the Alpine repository', 'Every downloadable file on the site: the unencrypted iPod classic 2.0.5 firmware zip, RepriseOS, Rockbox and fork releases as .bin packages, the Click Wheel Games Preservation Project game archive, and the signed Alpine package repository for on-device Iridium updates.',
     'cyan',
lead('Every file, in one&nbsp;place.', 'The firmware packages, the game zips and the releases: what to download, and what each file is for.', y2('wheel/main-0.png', 480, 360, 'The RepriseOS main menu as the guest draws it'), go=get_buttons()) +
downloads.downloads_section('../') +
scene('yellow', '<h2 class="left">Also on this&nbsp;site.</h2><div class="right big"><p>The <a href="../get/">How to get it</a> page compares the firmwares and walks through Innioasis Updater. The <a href="../games/clickwheel/">game archive</a> has a card for every click-wheel package. vPod itself, for Mac, Windows, Linux, Android and the browser, downloads from the buttons above and in the footer of every page.</p><p class="updater-actions"><a class="go" href="../get/">How to get it</a> <a class="go" href="../games/clickwheel/">Game archive</a></p></div>') +
onward('night', '../get/', 'Not sure which one?', 'How to get it.'))
