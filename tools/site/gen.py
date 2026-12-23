#!/usr/bin/env python3
"""Write the pages of www/ from home.html and pages.py, so that all of them share one bar and one end.

Usage: python3 tools/site/gen.py. It only writes index.html files; styles, the wheel and pictures live in www/.
The look and the voice are described in docs/WEBSITE.md.
"""
import os, re
from extensions import build_body
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..', '..', 'www'))
NAV = [('iridium/', 'Iridium'), ('vpod/', 'vPod'), ('days/', 'A week with it'), ('guide/', 'First evening'), ('get/', 'How to get it'), ('sync/', 'Your music'), ('how-it-was-built/', 'How it was made'), ('credits/', 'People')]
END = [('repriseos/', 'RepriseOS'), ('repriseos/extensions/', 'All extensions'), ('ipod-classic/', 'iPod classic'), ('rockbox/', 'Rockbox'), ('lxde/', 'The desktop'), ('examples/', 'Everyday examples'), ('get/', 'How to get it'), ('progress/', 'What works tonight'), ('developers/', 'For developers')]
def bar(up, here):
    """The name and the page links on top; `up` leads back to the site's root, `here` is the open page."""
    li = ''.join('<li><a href="%s%s"%s>%s</a></li>' % (up, h, ' aria-current="page"' if h == here else '', t) for h, t in NAV)
    return ('<!-- bar --><a class="skip" href="#main">Skip to the story</a>\n<header class="bar"><a class="name" href="%s">Iridium &amp; vPod</a>\n'
            '<nav aria-label="Pages"><details><summary>Menu</summary><ul>%s</ul></details></nav></header><!-- /bar -->' % (up or './', li))
def end(up):
    """The last block of every page: all links and the legal line."""
    li = ''.join('<li><a href="%s%s">%s</a></li>' % (up, h, t) for h, t in NAV + END)
    return ('<!-- end --><footer class="end"><div>\n<ul>%s<li><a href="https://github.com/ryan-specter/y2linux-vpod">The code on GitHub</a></li></ul>\n'
            '<p class="small">Iridium and vPod are made by <a href="https://ko-fi.com/teamslide">Ryan Specter</a> with AI coding tools (agentic development tools): Claude, Antigravity, Freebuff and Grok Build. This is a hobby project with no tie to Apple or Innioasis. iPod, iTunes and Finder are Apple’s names, used here to say what works with what. '
            'Every screen on this site is a real picture taken from the running software.</p>\n</div></footer><!-- /end -->' % li)
KIND = {'days/': 'flip', 'iridium/': 'bleed', 'vpod/': 'flip', 'repriseos/': 'rise', 'ipod-classic/': 'bleed', 'rockbox/': 'flip', 'lxde/': 'rise', 'examples/': 'rise', 'sync/': 'flip', 'how-it-was-built/': 'bleed'}
def page(path, title, desc, colour, body, scripts=''):
    """Write one page. `colour` is the poster colour of its first scene."""
    if path in KIND: body = body.replace('poster lead"', 'poster lead %s"' % KIND[path], 1)
    up = '../' * path.count('/')
    hexes = {'lime':'#b9e628','pink':'#ff6cb0','orange':'#ff8126','cyan':'#2cc3f2','violet':'#ab90ff','yellow':'#ffd21f','night':'#0b0b0d'}
    html = '''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>%s</title>
<meta name="description" content="%s">
<meta name="theme-color" content="%s">
<link rel="preload" href="%sassets/fonts/source-sans-3-latin.woff2" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="%sshared/poster.css">
</head>
<body data-poster="%s">
%s
<main id="main">
%s
</main>
%s
%s</body>
</html>
''' % (title, desc, hexes[colour], up, up, colour, bar(up, path), body.strip(), end(up), scripts)
    d = os.path.join(OUT, path); os.makedirs(d, exist_ok=True)
    open(os.path.join(d, 'index.html'), 'w').write(html)
if __name__ == '__main__':
    s = open(os.path.join(HERE, 'home.html')).read()
    s = re.sub(r'<!-- bar -->.*?<!-- /bar -->', lambda m: bar('', ''), s, flags=re.S); s = re.sub(r'<!-- end -->.*?<!-- /end -->', lambda m: end(''), s, flags=re.S)
    open(OUT + '/index.html', 'w').write(s)
    ns = {'page': page, 'build_extensions': lambda: build_body(OUT)}
    exec(open(os.path.join(HERE, 'pages.py')).read(), ns)
