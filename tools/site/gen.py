#!/usr/bin/env python3
"""Write the pages of www/ from home.html and pages.py, so that all of them share one bar and one end.

Usage: python3 tools/site/gen.py. It writes index.html, sitemap.xml and robots.txt; styles, the wheel and pictures live in www/.
The look and the voice are described in docs/WEBSITE.md.
"""
import html, os, re
from extensions import build_body
from glyphs import glyphify
import progress
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.normpath(os.path.join(HERE, '..', '..', 'www'))
SITE = 'https://ryan-specter.github.io/y2linux-vpod/'
SHARE_IMAGE = SITE + 'assets/iridium-dark-home.png'
NAV = [('iridium/', 'Iridium'), ('vpod/', 'vPod'), ('guide/', 'Getting started'), ('everyday/', 'Everyday tasks'), ('sync/', 'Your music'), ('developers/', 'For developers')]
# The footer groups every page once: firmware, guides, then the project.
END_GROUPS = [
    ('Firmwares and players', [('repriseos/', 'RepriseOS'), ('repriseos/extensions/', 'All extensions'), ('ipod-classic/', 'iPod classic'), ('rockbox/', 'Rockbox'), ('lxde/', 'Iridium Full desktop'), ('classy/', 'Classy compared'), ('cost/', 'Restomod cost')]),
    ('Guides', [('guide/', 'Getting started'), ('guide/rockbox/', 'Rockbox first steps'), ('games/', 'Games'), ('everyday/', 'Everyday tasks'), ('controls/', 'Every button'), ('finding-your-way/', 'Every menu'), ('sync/', 'Your music')]),
    ('The project', [('iridium/', 'Iridium'), ('vpod/', 'vPod'), ('days/', 'A week with it'), ('examples/', 'Everyday examples'), ('how-it-was-built/', 'How it was made'), ('progress/', 'What works so far'), ('get/', 'How to get it'), ('developers/', 'For developers'), ('credits/', 'People')]),
]
def bar(up, here):
    """The name and the page links on top; `up` leads back to the site's root, `here` is the open page."""
    li = ''.join('<li><a href="%s%s"%s>%s</a></li>' % (up, h, ' aria-current="page"' if h == here else '', t) for h, t in NAV)
    return ('<!-- bar --><a class="skip" href="#main">Skip to the story</a>\n<header class="bar"><a class="name" href="%s">Iridium &amp; vPod</a>\n'
            '<nav aria-label="Pages"><details><summary>Menu</summary><ul>%s</ul></details></nav></header><!-- /bar -->' % (up or './', li))
def end(up):
    """The last block of every page: every page once, in three groups, and the legal line."""
    cols = ''.join('<div><h2>%s</h2><ul>%s</ul></div>' % (name, ''.join('<li><a href="%s%s">%s</a></li>' % (up, h, t) for h, t in items)) for name, items in END_GROUPS)
    li = '<li><a href="https://github.com/ryan-specter/y2linux-vpod">The code on GitHub</a></li>'
    return ('<!-- end --><footer class="end"><div>\n<div class="cols">%s<ul class="links">%s</ul></div>\n'
            '<p class="small"><strong>vPod is an iPod Classic emulator: an iPod emulator for the Innioasis Y2.</strong> Iridium is the Linux distribution, forked from <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a>, that runs it on the Innioasis Y2.</p>\n'
            '<p class="small">Iridium and vPod are made by <a href="https://ko-fi.com/teamslide">Ryan Specter</a> with AI coding tools (agentic development tools): Claude, Antigravity, Freebuff and Grok Build. This is a hobby project with no tie to Apple or Innioasis. iPod, iTunes and Finder are Apple’s names, used here to say what works with what. '
            'Every screen on this site is a real picture taken from the running software.</p>\n</div></footer><!-- /end -->' % (cols, li))
KIND = {'days/': 'flip', 'iridium/': 'bleed', 'vpod/': 'flip', 'repriseos/': 'rise', 'ipod-classic/': 'bleed', 'rockbox/': 'flip', 'lxde/': 'rise', 'examples/': 'rise', 'sync/': 'flip', 'how-it-was-built/': 'bleed'}
def page(path, title, desc, colour, body, scripts=''):
    """Write one page. `colour` is the poster colour of its first scene."""
    if path in KIND: body = body.replace('poster lead"', 'poster lead %s"' % KIND[path], 1)
    up = '../' * path.count('/')
    hexes = {'lime':'#b9e628','pink':'#ff6cb0','orange':'#ff8126','cyan':'#2cc3f2','violet':'#ab90ff','yellow':'#ffd21f','night':'#0b0b0d'}
    url = SITE + path
    t = html.escape(title, quote=True)
    d_attr = html.escape(desc, quote=True)
    html_out = '''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>%s</title>
<meta name="description" content="%s">
<link rel="canonical" href="%s">
<meta property="og:type" content="website">
<meta property="og:site_name" content="Iridium and vPod">
<meta property="og:title" content="%s">
<meta property="og:description" content="%s">
<meta property="og:url" content="%s">
<meta property="og:image" content="%s">
<meta name="twitter:card" content="summary">
<meta name="twitter:title" content="%s">
<meta name="twitter:description" content="%s">
<meta name="twitter:image" content="%s">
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
''' % (t, d_attr, url, t, d_attr, url, SHARE_IMAGE, t, d_attr, SHARE_IMAGE, hexes[colour], up, up, colour, bar(up, path), body.strip(), end(up), scripts)
    d = os.path.join(OUT, path); os.makedirs(d, exist_ok=True)
    open(os.path.join(d, 'index.html'), 'w').write(glyphify(html_out))
if __name__ == '__main__':
    s = open(os.path.join(HERE, 'home.html')).read()
    s = re.sub(r'<!-- bar -->.*?<!-- /bar -->', lambda m: bar('', ''), s, flags=re.S); s = re.sub(r'<!-- end -->.*?<!-- /end -->', lambda m: end(''), s, flags=re.S)
    open(OUT + '/index.html', 'w').write(glyphify(s))
    ns = {'page': page, 'OUT': OUT, 'build_extensions': lambda: build_body(OUT), 'progress': progress}
    for f in ('pages.py', 'guides.py'): exec(open(os.path.join(HERE, f)).read(), ns)
    pages = []
    for base, _, files in os.walk(OUT):
        if 'index.html' in files:
            rel = os.path.relpath(base, OUT).replace(os.sep, '/')
            pages.append(SITE if rel == '.' else SITE + rel + '/')
    pages.sort(key=lambda u: (u != SITE, u))
    with open(os.path.join(OUT, 'sitemap.xml'), 'w') as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n')
        for loc in pages:
            f.write('  <url><loc>%s</loc></url>\n' % html.escape(loc))
        f.write('</urlset>\n')
    with open(os.path.join(OUT, 'robots.txt'), 'w') as f:
        f.write('User-agent: *\nAllow: /\n\nSitemap: %ssitemap.xml\n' % SITE)
