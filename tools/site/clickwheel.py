"""The Click Wheel Games Preservation Project page: one card for every game
package in games/clickwheel-games, populated from metadata.json written by
tools/games-assets.
"""
import html
import json
import os

PLATFORM = {1: "iPod 5G", 2: "iPod nano", 3: "iPod classic"}
MONTHS = ("January", "February", "March", "April", "May", "June", "July",
          "August", "September", "October", "November", "December")


def date_text(value):
    try:
        y, m, d = (int(x) for x in value.split("-"))
        return "%d %s %d" % (d, MONTHS[m - 1], y)
    except (ValueError, IndexError):
        return value


def mb(size):
    return "%.1f MB" % (size / 1_000_000.0) if size >= 1_000_000 else "%d KB" % max(1, size // 1000)


def add_page(page, lead, img, onward, route):
    root = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    meta = json.load(open(os.path.join(root, "games", "clickwheel-games", "metadata.json"), encoding="utf-8"))
    games = meta["games"]
    canonical = [g for g in games if not g.get("is_duplicate")]
    canonical.sort(key=lambda g: (g["name"].casefold(), g["version"], g["file"].casefold()))
    duplicates = {}
    for g in games:
        if g.get("is_duplicate"):
            duplicates.setdefault(g.get("duplicate_of"), []).append(g)
    featured = next((g for g in canonical if g["slug"] == "tetris-1-2-66686"), canonical[0])
    platform_date = featured["released"] if featured.get("released") else ""
    hero_pic = img(featured["splash_www"][len("assets/"):] if featured["splash_www"].startswith("assets/") else featured["splash_www"], 320, 216,
                   "The launching artwork of %s in the repository" % featured["name"],
                   up="../../assets/", cap="%s, one of the %d preserved games." % (featured["name"], len(canonical)),
                   lazy=False)
    cards = []
    for g in canonical:
        alt = "%s launching artwork" % g["name"]
        icon = ""
        if g.get("icon_www"):
            icon = '<img class="exticon" src="../../%s" width="320" height="240" loading="lazy" alt="%s icon">' % (
                html.escape(g["icon_www"], quote=True), html.escape(g["name"], quote=True))
        platforms = ", ".join(PLATFORM.get(p, "platform %d" % p) for p in g.get("platforms", [])) or "not listed in the manifest"
        released = date_text(g["released"]) if g.get("released") else "release date not listed"
        publisher = g.get("publisher") or "publisher not listed"
        extra = ""
        if duplicates.get(g["slug"]):
            links = " ".join('<a href="%s">%s</a>' % (html.escape(d["download_url"], quote=True), html.escape(d["file"])) for d in duplicates[g["slug"]])
            extra = '<p class="extnote">Another copy is in the repository: %s</p>' % links
        cards.append(
            '<article class="ext gamecard" id="%s">'
            '<a href="../../%s"><img class="extshot" src="../../%s" width="320" height="216" loading="lazy" alt="%s"></a>'
            '<div class="exthead">%s<div><h3>%s <span class="extstatus">v%s</span></h3>'
            '<p class="extmeta">%s &middot; %d platforms</p></div></div>'
            '<p class="extdesc">%s</p>'
            '<p class="extdetail">Released %s. Playable on %s.</p>'
            '<p class="extlinks"><a href="%s">Download package (%s)</a> &middot; <a href="%s">View manifest and files on GitHub</a></p>%s'
            '</article>' % (
                html.escape(g["slug"], quote=True), html.escape(g["splash_www"], quote=True),
                html.escape(g["splash_www"], quote=True), html.escape(g["name"], quote=True),
                icon, html.escape(g["name"]), html.escape(g["version"]),
                html.escape(publisher), len(g.get("platforms", [])),
                html.escape(g.get("description", "")), html.escape(released),
                html.escape(platforms), html.escape(g["download_url"], quote=True),
                mb(g["size"]), html.escape(g["source_url"], quote=True), extra))
    body = (
        lead('Every click-wheel game,&nbsp;saved.',
             'The Click Wheel Games Preservation Project keeps the click-wheel games from the iTunes Store available to play on an iPod classic and in vPod. This page lists the %d game packages in our repository with their own icons, launching artwork, manifests, developer, version and download links.' % len(games),
             hero_pic) +
        '<article class="read extpage">'
        '<p class="small">Every game below has a zip in <code>games/clickwheel-games</code>, an untouched <code>Manifest.plist</code>, a <code>iTunesArtwork</code> icon and a 320x216 launching-artwork image extracted by <code>tools/games-assets</code>. The machine-readable list is <code>games/clickwheel-games/metadata.json</code>. The repository has %d packages: %d unique titles and %d duplicate copies.</p>'
        '<p class="small">The package metadata comes from each zip. The game packages do not contain a long synopsis, so the description below is built from the title, publisher and release date inside each package.</p>'
        '<section class="extgroup"><h2 id="games">All games</h2>'
        '<div class="extgrid">%s</div></section>'
        '<p class="small">Every game name, picture and character belongs to its owner. Click-wheel games come from public archival sources, and you must own a copy lawfully to play them. The Iridium and vPod developers take no responsibility for use that goes against the terms on which a game was sold.</p>'
        '</article>' % (
            len(games), len(canonical), len(games) - len(canonical),
            "\n".join(cards)) +
        onward('violet', '../../games/', 'See how to install them on the Y2.', 'Games on the&nbsp;Y2'))
    page('games/clickwheel/', 'Click Wheel Games Preservation Project: game archive',
         'Browse the Click Wheel Games Preservation Project archive: icons, launching artwork, descriptions, developer, version and downloads for every click-wheel game package in the repository.',
         'violet', body)
