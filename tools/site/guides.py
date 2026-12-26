"""The how-to pages: every button, finding your way, everyday tasks. gen.py runs this after pages.py, with its helpers.

A key's drawing alone is hard to look up, so tables use key(): the drawing and the name beside it.
The pictures in www/assets/guide/ are real screens with made-up songs, networks and devices.
"""
GUIDE = '../assets/guide/'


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
        img('guide/' + f, 480 if f.startswith('qm-') else 320, 360 if f.startswith('qm-') else 240, alt, cap=cap) for f, alt, cap in items))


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

BOTH = key('Menu/Back') + ' and ' + key('Select/OK')
page('controls/', 'Every button on the Y2: RepriseOS, iPod classic and Rockbox', 'What the wheel and the buttons of the Innioasis Y2 do in RepriseOS, the iPod classic software and Rockbox: every press, long press and pair of buttons.', 'yellow',
lead('Every button.', 'A wheel and five buttons on the front. Volume and Power on the right side. This page says what each one does in RepriseOS, the iPod classic software and Rockbox.', FRONT, 'left5', 'right7') +
'''<article class="read">
<h2>The same everywhere</h2>
<p>These work with every firmware, on every screen.</p>''' +
table(('You do this', 'This happens'), (
  ('Press ' + BOTH + ' together', 'The Quick Menu opens. USB, Wi-Fi, Bluetooth, where the sound comes out and switching off are in there.'),
  ('Press <kbd>Power</kbd> once', 'Hold goes on. The wheel and all other buttons do nothing now, and the music plays on. Press it once more and Hold is off. If the screen was dark, the first press only lights it.'),
  ('Long press on <kbd>Power</kbd>, 10 seconds', 'The player restarts.'),
  ('Press both <kbd>Volume</kbd> buttons together', 'Takes a picture of the screen. It waits in the Photos folder on the player’s disk after you have shut the iPod software down.'),
  ('Press ' + key('Previous') + ', ' + key('Next') + ' and ' + key('Play/Pause') + ' together', 'Makes the picture small and sharp, or as big as the screen again. If there is suddenly a black frame around everything, press these three once more.'),
)) + '''
<p>A <strong>long press</strong> means: keep the button down for about a second.</p>
<h2 id="ipod">RepriseOS and iPod&nbsp;classic</h2>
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
<h2 id="rockbox">Rockbox</h2>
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
  ('<kbd>Volume</kbd> on the side', 'Nothing. Rockbox 4.0 does not know these two buttons yet. While a song is on the screen, the wheel sets the volume.'),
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
<h2 id="nothing-happens">Nothing happens when you press?</h2>
<p>Then Hold is on. Press <strong>Power</strong> once on a lit screen and try again. There is no separate Hold switch on the Y2.</p>
<p>If that does not help, keep Power pressed for 10 seconds. The player restarts, and your music stays where it is.</p>
</article>''' +
onward('lime', 'examples/', 'Now you know the buttons.', 'Try one small&nbsp;thing.'))
