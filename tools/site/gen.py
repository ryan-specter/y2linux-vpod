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
NAV = [('iridium/', 'Iridium'), ('vpod/', 'vPod'), ('guide/repriseos/', 'Getting started'), ('everyday/', 'Everyday tasks'), ('sync/', 'Your music'), ('developers/', 'For developers')]
# Where the preview builds live. Change these in one place: the hero row, the footer and every download link read them.
RELEASE_TAG = 'v0.10.0'
RELEASE_REPO = 'https://github.com/ryan-specter/y2linux-vpod'
RELEASE_URL = '%s/releases/tag/%s' % (RELEASE_REPO, RELEASE_TAG)
RELEASE_FILE = '%s/releases/download/%s/' % (RELEASE_REPO, RELEASE_TAG)
# (platform key for get.js, label, asset file name in the release)
# Only the platforms whose builds are tested and shown (owner 09:41Z: the Windows and
# Linux builds are not tested; they come back here when they are).
GET_BUILDS = (
    ('macos', 'macOS', 'vPod-macOS-universal-0.10.1-20270102T0243Z.dmg'),
    ('android', 'Android', 'vPod-Android-arm64-v7a-0.10.1-20270102T0406Z-full.apk'),
)
# "Use On Web": the public browser port (the static app bundle under www/vpod/web/, copied by the web lane).
# Unset while the web guest is broken (owner 09:41Z: hide the web build until it works):
# set the URL back to re-enable the Use On Web buttons everywhere.
WEB_PORT_URL = ''
ISSUES_URL = 'https://github.com/ryan-specter/y2linux-vpod/issues/new'

def get_files():
    """The named files, one per tested platform: the explicit macOS and Android downloads next to the Get it button."""
    items = ['<a href="%s%s"><strong>%s</strong> %s</a>' % (RELEASE_FILE, name, label, name) for key, label, name in GET_BUILDS]
    items.append('<a href="%s">All preview releases</a>' % RELEASE_URL)
    return '<p class="get-files"><strong>Download by platform:</strong> ' + ' · '.join(items) + '</p>'

def get_buttons():
    """The hero CTA row: Get it for the visitor's platform (www/shared/get.js swaps it), Download Preview, Use On Web, and the named files."""
    builds = ''.join(' data-%s="%s"' % (key, html.escape(RELEASE_FILE + name, quote=True)) for key, label, name in GET_BUILDS)
    web = ('<a class="go alt" href="%s">Use On Web</a>' % html.escape(WEB_PORT_URL, quote=True)) if WEB_PORT_URL else '<span class="go soon">Use On Web (soon)</span>'
    return '<p class="get-row"><a class="go get" href="%s" data-get%s>Get it</a> <a class="go alt" href="%s">Download Preview</a> %s</p>%s' % (RELEASE_URL, builds, RELEASE_URL, web, get_files())

def get_footer():
    """The footer CTA on every page: one button per platform to the preview release, plus every release."""
    buttons = ''.join('<a class="go" href="%s%s">%s <small>%s</small></a>' % (RELEASE_FILE, name, label, name) for key, label, name in GET_BUILDS)
    return ('<div class="end-get"><h2>Get vPod for your computer</h2><p class="get-row">%s</p>'
            '<p class="small"><a href="%s">Every preview release on GitHub (tag %s)</a>. vPod is a preview: expect bugs, and <a href="%s">tell us what goes wrong</a>.</p></div>'
            % (buttons, RELEASE_URL, RELEASE_TAG, ISSUES_URL))

# The footer groups every page once: firmware, guides, then the project.
END_GROUPS = [
    ('Firmwares and players', [('repriseos/', 'RepriseOS'), ('rockbox/', 'Rockbox'), ('ipod-classic/', 'iPod classic'), ('lxde/', 'Iridium Full desktop'), ('repriseos/extensions/', 'All extensions'), ('classy/', 'Classy compared'), ('cost/', 'Restomod cost')]),
    ('Guides', [('guide/repriseos/', 'Getting started'), ('guide/', 'All first steps'), ('guide/rockbox/', 'Rockbox first steps'), ('games/', 'Games'), ('games/clickwheel/', 'Click-wheel game archive'), ('downloads/', 'Downloads and resources'), ('everyday/', 'Everyday tasks'), ('controls/', 'Every button'), ('finding-your-way/', 'Every menu'), ('sync/', 'Your music'), ('troubleshooting/', 'Troubleshooting'), ('troubleshooting/usb/', 'Slow USB transfers')]),
    ('vPod on your device', [('vpod/y2/', 'vPod on the Y2'), ('vpod/mac/', 'vPod on a Mac'), ('vpod/android/', 'vPod on Android'), ('vpod/ios/', 'vPod on iPhone and iPad'), ('vpod/y2linux/', 'vPod on Y2Linux')]),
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
            '%s\n'
            '<p class="small"><strong>vPod is an iPod Classic emulator: an iPod emulator for the Innioasis Y2.</strong> Iridium is the Linux distribution, forked from <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a>, that runs it on the Innioasis Y2.</p>\n'
            '<p class="small">Iridium and vPod are made by <a href="https://ko-fi.com/teamslide">Ryan Specter</a> with AI coding tools (agentic development tools): Claude, Antigravity, Freebuff and Grok Build. This is a hobby project with no tie to Apple or Innioasis. iPod, iTunes and Finder are Apple’s names, used here to say what works with what. '
            'Every screen on this site is a real picture taken from the running software. Pictures of the Y2 are upscaled from its 320 x 240 display with the same smoothing the Y2 uses; pictures of the Mac and Android apps are shown as the apps drew them, and the Android phone on the vPod page is a drawn mockup frame around the app’s own capture. On everyday phones and computers the pictures can look softer or less sharp than the real screen on a Y2.</p>\n'
            '<p class="small"><strong>This is iPod classic firmware throughout, running on an experimental iPod classic emulator that is improving regularly.</strong> If you need help or run into an issue, <a href="https://discord.gg/zHrT2zrcek">join the Discord</a> and send a message, or <a href="%s">open an issue on GitHub</a>. Feature requests are welcome too.</p>\n</div></footer><!-- /end -->' % (cols, li, get_footer(), ISSUES_URL))
KIND = {'days/': 'flip', 'iridium/': 'bleed', 'vpod/': 'flip', 'repriseos/': 'rise', 'ipod-classic/': 'bleed', 'rockbox/': 'flip', 'lxde/': 'rise', 'examples/': 'rise', 'sync/': 'flip', 'how-it-was-built/': 'bleed'}
IMG_TAG = re.compile(r'<img\b[^>]*>')

def webp_twin(url, page_dir):
    """Use the .webp copy of an image when optimize-images.py made one beside the .png."""
    if not url or url.startswith(('http://', 'https://', 'data:', '//')):
        return url
    base, sep, query = url.partition('?')
    if not base.lower().endswith('.png'):
        return url
    target = os.path.normpath(os.path.join(page_dir, base.replace('/', os.sep)))
    if os.path.isfile(os.path.splitext(target)[0] + '.webp'):
        return base[:-4] + '.webp' + sep + query
    return url

def optimize_html(html_text, page_dir):
    """Swap to WebP copies, add async decoding and lazy loading below the fold.

    The first two images and the leader/hero player (div.screen) stay eager;
    images that already say loading or fetchpriority keep their setting.
    """
    html_text = html_text.replace('<div class="screen"><img ', '<div class="screen"><img data-eager ')
    seen = [0]

    def fix(m):
        tag = m.group(0)
        tag = re.sub(r'(?<![\w-])src="([^"]+)"', lambda mm: 'src="%s"' % webp_twin(mm.group(1), page_dir), tag)

        def fix_srcset(mm):
            out = []
            for cand in mm.group(1).split(','):
                bits = cand.strip().split()
                if bits:
                    bits[0] = webp_twin(bits[0], page_dir)
                out.append(' '.join(bits))
            return 'srcset="%s"' % ', '.join(out)

        tag = re.sub(r'srcset="([^"]*)"', fix_srcset, tag)
        eager = 'data-eager' in tag or 'fetchpriority="high"' in tag
        tag = tag.replace(' data-eager ', ' ')
        if 'decoding=' not in tag:
            tag = tag[:-1] + ' decoding="async">'
        if not eager and seen[0] >= 2 and 'loading=' not in tag:
            tag = tag[:-1] + ' loading="lazy">'
        seen[0] += 1
        return tag

    return IMG_TAG.sub(fix, html_text)

def write_page(path, html_text):
    html_text = optimize_html(html_text, os.path.dirname(path))
    open(path, 'w').write(glyphify(html_text))
def page(path, title, desc, colour, body, scripts='', head=''):
    """Write one page. `colour` is the poster colour of its first scene. `head` is what www/shared/route.js has to know about it."""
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
<script src="%sshared/route.js"%s></script>
</head>
<body data-poster="%s">
%s
<main id="main">
%s
</main>
%s
<script src="%sshared/get.js" defer></script>
%s</body>
</html>
''' % (t, d_attr, url, t, d_attr, url, SHARE_IMAGE, t, d_attr, SHARE_IMAGE, hexes[colour], up, up, up, head, colour, bar(up, path), body.strip(), end(up), up, scripts)
    d = os.path.join(OUT, path); os.makedirs(d, exist_ok=True)
    write_page(os.path.join(d, 'index.html'), html_out)
if __name__ == '__main__':
    ns = {'page': page, 'OUT': OUT, 'build_extensions': lambda: build_body(OUT), 'progress': progress, 'get_buttons': get_buttons}
    for f in ('pages.py', 'guides.py'): exec(open(os.path.join(HERE, f)).read(), ns)
    s = open(os.path.join(HERE, 'home.html')).read()
    for name, text in (('bar', bar('', '')), ('pick', ns['pick']('', lambda slug: 'guide/%s/' % slug, 'assets/')), ('end', end('')), ('get', get_buttons())):
        s = re.sub(r'<!-- %s -->.*?<!-- /%s -->' % (name, name), lambda m: text, s, flags=re.S)
    write_page(OUT + '/index.html', s)
    pages = []
    for base, _, files in os.walk(OUT):
        rel = os.path.relpath(base, OUT).replace(os.sep, '/')
        # www/vpod/web/index.html is the Web Preview app's shell, owned by the
        # web lane: no gen page and no sitemap entry for it. The describe page
        # at vpod/web/about/ stays listed.
        if 'index.html' in files and rel != 'vpod/web' and not rel.startswith('vpod/web/'):
            pages.append(SITE if rel == '.' else SITE + rel + '/')
    pages.sort(key=lambda u: (u != SITE, u))
    with open(os.path.join(OUT, 'sitemap.xml'), 'w') as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n')
        for loc in pages:
            f.write('  <url><loc>%s</loc></url>\n' % html.escape(loc))
        f.write('</urlset>\n')
    with open(os.path.join(OUT, 'robots.txt'), 'w') as f:
        f.write('User-agent: *\nAllow: /\n\nSitemap: %ssitemap.xml\n' % SITE)
