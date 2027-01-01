#!/usr/bin/env python3
"""Turn print-button names in site copy into the solar button glyphs.

The glyph artwork comes from y1-community/solar (www/assets/btn_*.png); the two
round arrows for a turn of the wheel were drawn to match (btn_turn_*.svg). CSS
masks let each glyph take the colour of the text around it. Use glyph_css() in
a stylesheet and glyphify() on finished HTML. The wheel itself stays a word.
"""
import re

BUTTONS = {
    'back': ('btn_back.png', 127 / 48, 'Menu/Back'),
    'ok': ('btn_ok.png', 1, 'Select/OK'),
    'play': ('btn_play_pause.png', 133 / 48, 'Play/Pause'),
    'prev': ('btn_prev.png', 92 / 48, 'Previous'),
    'next': ('btn_next.png', 92 / 48, 'Next'),
    # No label: a turn is a gesture nobody printed on the player, so its words stay beside the arrow.
    'cw': ('btn_turn_cw.svg', 1, ''),
    'ccw': ('btn_turn_ccw.svg', 1, ''),
}


def glyph(name):
    """One inline glyph that takes the colour of its surrounding text."""
    _, _, label = BUTTONS[name]
    if not label:
        return '<span class="ug ug-%s" aria-hidden="true"></span>&nbsp;' % name
    return ('<span class="ug ug-%s" role="img" aria-label="%s" title="%s"></span>'
            % (name, label, label))


def glyph_css(prefix):
    """CSS for the glyphs. `prefix` is relative to the stylesheet, e.g. '../assets/'."""
    out = ['.ug{display:inline-block;height:1em;vertical-align:-.16em;margin:0 .06em;'
           'background-color:currentColor;-webkit-mask-repeat:no-repeat;mask-repeat:no-repeat;'
           '-webkit-mask-position:center;mask-position:center;-webkit-mask-size:contain;'
           'mask-size:contain}']
    for name, (file, ratio, _) in BUTTONS.items():
        url = prefix + file
        out.append('.ug-%s{width:%.3fem;-webkit-mask-image:url("%s");mask-image:url("%s")}'
                   % (name, ratio, url, url))
    return '\n'.join(out) + '\n'


# Phrases that contain a button word but are screen names or commands, not buttons.
KEEP = [
    'Main Menu', 'Quick Menu', 'Context Menu', 'Music Menu', 'Chapter Menu', 'Sound Menu',
    'Menu Covers', 'Up Next', 'Play Next', 'Play Last', 'Play Count', 'Play all', 'Play from beginning',
    'Play or Save', 'Play and Save', 'Play starts', 'Play and skip counts',
    'Next on the list', 'Next Track', 'Select Album', 'Select All',
    'Button drawings', 'button drawings', 'vPod Play',
]
SKIP_TAGS = {'pre', 'code', 'kbd', 'script', 'style', 'svg', 'textarea', 'title', 'summary'}


def _text(segment):
    held = {}
    for phrase in KEEP:
        for variant in (phrase, phrase.replace(' ', '&nbsp;')):
            if variant in segment:
                key = '\x00%d\x00' % len(held)
                held[key] = variant
                segment = segment.replace(variant, key)
    tokens = {}
    def g(name):
        key = '\x01%d\x01' % len(tokens)
        tokens[key] = glyph(name)
        return key
    # Long forms first. Inserted markup stays behind a token, so its aria labels are not replaced.
    segment = re.sub(r'Menu/Back', lambda m: g('back'), segment)
    segment = re.sub(r'(?:Select|Center)/OK', lambda m: g('ok'), segment)
    segment = re.sub(r'Play/Pause', lambda m: g('play'), segment)
    segment = re.sub(r'\b[Tt]urn(?: the wheel)? (counter-)?clockwise\b',
                     lambda m: g('ccw' if m.group(1) else 'cw') + m.group(0), segment)
    segment = re.sub(r'\bSelect\b', lambda m: g('ok'), segment)
    segment = re.sub(r'\bCenter\b', lambda m: g('ok'), segment)
    segment = re.sub(r'\bPrevious\b', lambda m: g('prev'), segment)
    segment = re.sub(r'\bNext\b', lambda m: g('next'), segment)
    # "Play the radio" and "Play FLAC files" are the verb, not the button.
    segment = re.sub(r'\bPlay\b(?! (?:the|an?|[A-Z]\w*)\b)', lambda m: g('play'), segment)
    segment = re.sub(r'\bMenu\b', lambda m: g('back'), segment)
    for key, phrase in held.items():
        segment = segment.replace(key, phrase)
    for key, markup in tokens.items():
        segment = segment.replace(key, markup)
    return segment


def glyphify(html_text):
    """Replace button names in visible HTML text. Tags, attributes and code stay as they are."""
    parts = re.split(r'(<[^>]*>)', html_text)
    skip = []
    out = []
    for part in parts:
        if part.startswith('<') and part.endswith('>'):
            m = re.match(r'<\s*(/?)\s*([A-Za-z0-9]+)', part)
            if m:
                closing, tag = m.group(1), m.group(2).lower()
                if tag in SKIP_TAGS:
                    if closing:
                        if skip and skip[-1] == tag:
                            skip.pop()
                    elif not part.rstrip().endswith('/>'):
                        skip.append(tag)
            out.append(part)
        else:
            out.append(part if skip else _text(part))
    return ''.join(out)


def test():
    """Verify KEEP phrases (with space or &nbsp;), SKIP_TAGS, and real button glyphs."""
    for phrase in (
        'Quick Menu', 'Quick&nbsp;Menu', 'Main&nbsp;Menu',
        'Play or Save', 'Play and Save', 'Play starts', 'Play and skip counts',
        'Play the radio',
    ):
        got = glyphify('<p>%s</p>' % phrase)
        assert 'ug-' not in got, 'unexpected glyph in %r: %s' % (phrase, got)
    for raw in ('<code>Menu</code>', '<pre>Play</pre>', '<kbd>Next</kbd>'):
        assert glyphify(raw) == raw, 'SKIP_TAGS modified %r' % raw
    for text, expected in (
        ('Hold Menu/Back and Select/OK', ('ug-back', 'ug-ok')),
        ('Play changes the letters', ('ug-play',)),
        ('Previous rubs out', ('ug-prev',)),
        ('Next is done', ('ug-next',)),
        ('Turn the wheel clockwise', ('ug-cw',)),
    ):
        got = glyphify('<p>%s</p>' % text)
        for cls in expected:
            assert cls in got, 'missing %s for %r: %s' % (cls, text, got)


if __name__ == '__main__':
    test()
    print('glyphs --test: ok')
