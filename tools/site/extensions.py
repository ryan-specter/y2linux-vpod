"""Build the body of the RepriseOS extension catalog page.

The data lives in repriseos-extensions.json, collected from repriseos.com/extensions,
its extension pages and the public extension repositories on 23 December 2026.
Pictures live under www/assets/extensions. The page is plain HTML for the poster site.
"""
import html
import json
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))


def _size(www, rel):
    """Return (width, height) from a PNG header, or a 320x240 default."""
    path = os.path.join(www, "assets", rel)
    try:
        head = open(path, "rb").read(32)
        if head[:8] == b"\x89PNG\r\n\x1a\n":
            return struct.unpack(">II", head[16:24])
    except OSError:
        pass
    return (320, 240)


def _e(text):
    return html.escape(text or "", quote=True).replace("\u2014", "-").replace("\u2013", "-")


def _icon(www, rel, alt, cls="exticon"):
    if not rel:
        return ""
    w, h = _size(www, rel)
    return ('<img class="%s" src="../../assets/%s" width="%d" height="%d" alt="%s" loading="lazy">'
            % (cls, _e(rel), w, h, _e(alt)))


def _shots(www, shots, alt_base):
    out = []
    for i, item in enumerate(shots or []):
        if isinstance(item, (list, tuple)):
            rel, alt = item[0], (item[1] if len(item) > 1 else "")
        else:
            rel, alt = item, ""
        alt = alt or "%s screenshot %d" % (alt_base, i + 1)
        w, h = _size(www, rel)
        out.append('<figure><img class="extshot" src="../../assets/%s" width="%d" height="%d" alt="%s" loading="lazy"></figure>'
                   % (_e(rel), w, h, _e(alt)))
    return '<div class="extshots">%s</div>' % "".join(out) if out else ""


def _badge(status):
    return '<span class="extstatus">%s</span>' % _e(status or "Beta") if status else ""


def _official_card(www, x):
    meta = "%s - v%s" % (x.get("author_version", ""), "") if False else x.get("author_version", "")
    return ('<article class="ext" id="ext-%s">'
            '<div class="exthead">%s<div><h3>%s %s</h3><p class="extmeta"><a href="%s">%s</a></p></div></div>'
            '<p class="extdesc">%s</p>'
            '%s'
            '%s'
            '<p class="extlinks"><a href="%s">Read it on repriseos.com</a> <span aria-hidden="true">/</span> <a href="%s">Source: %s</a></p>'
            '</article>'
            % (_e(x.get("slug", "")), _icon(www, x.get("icon", ""), "Icon for %s" % x.get("name", "")),
               _e(x.get("name", "")), _badge(x.get("status")), _e(x.get("source_url") if x.get("slug") in ("skip", "lock-screen") else x.get("repriseos_url", "https://repriseos.com/extensions")), _e(meta), _e(x.get("description", "")),
               '<p class="extdetail">%s</p>' % _e(x.get("detail", "")) if x.get("detail") else "",
               _shots(www, x.get("screenshots", []), x.get("name", "")),
               _e(x.get("repriseos_url", "https://repriseos.com/extensions")),
               _e(x.get("source_url", "")), _e(x.get("repo", "GitHub"))))


def _feature_card(www, f):
    return ('<article class="ext feature">'
            '<div class="exthead"><div><h3>%s</h3><p class="extmeta">%s</p></div></div>'
            '<p class="extdesc">%s</p>%s'
            '<p class="extlinks"><a href="https://repriseos.com/#features">Read it on repriseos.com</a></p>'
            '</article>'
            % (_e(f.get("name", "")), _e(f.get("where", "")), _e(f.get("desc", "")),
               _shots(www, f.get("shots", []), f.get("name", ""))))


def _our_card(www, o):
    shots_block = _shots(www, o.get("screenshots", []), o.get("name", ""))
    return ('<article class="ext ourown" id="our-%s">'
            '<div class="exthead">%s<div><h3>%s %s</h3><p class="extmeta"><a href="%s">%s - v%s</a></p></div></div>'
            '<p class="extdesc">%s</p><p class="extdetail">%s</p>%s'
            '<p class="extlinks"><a href="%s">Source in y2linux-vpod</a></p>'
            '</article>'
            % (_e(o.get("name", "").lower().replace(" ", "-").replace("...", "")),
               _icon(www, o.get("icon", ""), "Icon for %s" % o.get("name", "")),
               _e(o.get("name", "")), _badge(o.get("status")), _e(o.get("source_url", "https://github.com/ryan-specter/y2linux-vpod")), _e(o.get("tags", "")), _e(o.get("version", "")),
               _e(o.get("description", "")), _e(o.get("detail", "")), shots_block,
               _e(o.get("source_url", "https://github.com/ryan-specter/y2linux-vpod"))))


def build_body(www):
    """Return the HTML body for repriseos/extensions/."""
    data = json.load(open(os.path.join(HERE, "repriseos-extensions.json"), encoding="utf-8"))
    official = data.get("official", [])
    ours = data.get("ours", [])
    features = data.get("features", [])
    lyrics = data.get("lyrics", {})
    groups = ["Playback and the library", "Sound and listening", "System and appearance"]
    out = []
    out.append('''<section class="poster lead" data-poster="pink"><div class="in">
<div class="left"><h1>Every extension, in one place.</h1>
<p class="big">RepriseOS is more than the firmware. A shelf of extensions adds playback tools, sound shaping and new corners to the iPod menus.</p>
<p><a class="go" href="#ours">Our own extensions</a> <a class="go" href="https://repriseos.com/extensions">Official catalog on repriseos.com</a></p></div>
<div class="right big"><p>This page gathers the official RepriseOS extensions, the features on repriseos.com, a community lyrics viewer and the extensions built here for the Y2.</p>
<p>Every card links back to <a href="https://repriseos.com/extensions">repriseos.com</a> and to its source. Names, icons, screenshots and descriptions belong to their authors.</p></div>
</div></section>''')
    out.append('<article class="read extpage">')
    out.append('''<div class="wide"><h2 id="ours">Made here: our own extensions</h2>
<p>These are the RepriseOS and Iridium extensions written for this project. They ship with the Y2 builds and are published in our own repository folder, <code>repriseOS-extensions/packages/</code> in <a href="https://github.com/ryan-specter/y2linux-vpod">ryan-specter/y2linux-vpod</a>, with a mirror path in <code>y1-community/y2linux-vpod</code>. Every first-install zip embeds the same packages at <code>/data/podium/own-extensions/</code> so they work offline. Each one keeps the guest in charge: the iPod software draws the screen, while vPod carries the requests to the Y2 radio, network or update channel.</p>
<p><strong>Rockbox Wi-Fi and Bluetooth add-ons are a work in progress.</strong> The Quick Menu works on every firmware: hold <strong>Menu/Back</strong> and <strong>Select/OK</strong> together at any time for Bluetooth, Wi-Fi and Audio Output settings.</p>
<p><strong>Update Extensions.</strong> RepriseOS Get More..., Iridium Get More and Quick Menu Get More each have an Update Extensions action. It stages the newest versions of every installed RepriseOS and Iridium/vPod extension, follows their requirements, refreshes Linux payloads such as the YouTube Music helpers, and updates all our Rockbox add-ons in every <code>.rockbox</code> and <code>.rockbox-*</code> profile that has a plugin loader. The official catalog is the one the RepriseOS Installer desktop app reads; our own catalog is merged over it so our ids win. Full schema, payload and release details are in <a href="https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/EXTENSIONS.md">docs/EXTENSIONS.md</a>.</p>
<div class="extgrid ours">%s</div></div>''' % "".join(_our_card(www, o) for o in ours))

    out.append('''<div class="wide"><h2 id="features">RepriseOS itself: the features on repriseos.com</h2>
<p>The RepriseOS team built these features into the iPod software. Each one also has an extension or a settings row behind it. Descriptions and screenshots follow the official <a href="https://repriseos.com/#features">RepriseOS feature list</a>.</p>
<div class="extgrid featuregrid">%s</div></div>''' % "".join(_feature_card(www, f) for f in features))

    out.append('''<div class="wide"><h2 id="official">The official RepriseOS extension catalog</h2>
<p>%d extensions are listed in the official catalog on 23 December 2026, including the community entries that repriseos.com also lists (Skip by <a href="https://github.com/matteosandrin/ipod-skip">Matteo Sandrin</a> and Lock Screen by <a href="https://github.com/DrRetroMod/lock-screen">Dr.RetroMod</a>). The wording comes from each catalog card and extension page; the pictures come from repriseos.com and the extension repositories. <a href="https://repriseos.com/extensions">Browse the live catalog on repriseos.com</a>.</p></div>''' % len(official))
    for idx, group in enumerate(groups):
        items = [x for x in official if x.get("group") == group]
        if not items:
            continue
        out.append('<div class="wide extgroup"><h3 id="group-%d">%s</h3><div class="extgrid">%s</div></div>'
                   % (idx, _e(group), "".join(_official_card(www, x) for x in items)))

    if lyrics:
        l = lyrics
        out.append('''<div class="wide extgroup"><h2 id="lyrics">A playback extension worth knowing: Lyrics</h2>
<article class="ext lyrics"><div class="exthead">%s<div><h3>%s %s</h3><p class="extmeta"><a href="%s">%s - v%s</a></p></div></div>
<p class="extdesc">%s</p><p class="extdetail">%s</p>
%s
<p class="extnote">%s</p>
<p class="extlinks"><a href="%s">Lyrics guide and source</a> <span aria-hidden="true">/</span> <a href="https://github.com/aurelian-th/ipod-things">RevisionOS on GitHub</a></p>
</article></div>''' % (_icon(www, l.get("icon", ""), "Icon for Lyrics"), _e(l.get("name", "")),
                       _badge(l.get("status")), _e(l.get("source_url", "https://github.com/aurelian-th/ipod-things")), _e(l.get("author", "")), _e(l.get("version", "")),
                       _e(l.get("description", "")), _e(l.get("detail", "")),
                       _shots(www, l.get("screenshots", []), "Lyrics"), _e(l.get("note", "")),
                       _e(l.get("source_url", ""))))

    out.append('''<div class="wide credits"><h2 id="credits">Credits and thanks</h2>
<p>RepriseOS is made by its contributors and maintained at <a href="https://repriseos.com">repriseos.com</a>. Extension names, icons, screenshots, descriptions and settings paths on this page are the work of the RepriseOS contributors and the authors named on each card. They are reproduced here for documentation, with links back to the original pages and source repositories, and do not imply endorsement by the RepriseOS project.</p>
<p>The Lyrics extension belongs to its authors in the RevisionOS community; it is not part of the official RepriseOS catalog on 23 December 2026. Wi-Fi, Bluetooth, YouTube Music, Credits, Get More, Game Installer, Update RepriseOS, ExtDiag, Power Off and Voice Memos are written by <a href="https://ko-fi.com/teamslide">Ryan Specter</a> and the vPod contributors. Read the full <a href="../../credits/">credits page</a>.</p>
<p><a href="https://repriseos.com/extensions">repriseos.com/extensions</a> / <a href="https://github.com/RepriseOS/repriseos-extensions">RepriseOS extensions on GitHub</a> / <a href="https://github.com/RepriseOS/repriseos">RepriseOS firmware on GitHub</a></p></div>''')
    out.append('</article>')
    return "".join(out)
