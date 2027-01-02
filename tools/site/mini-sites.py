#!/usr/bin/env python3
"""Build the small poster-style GitHub Pages sites for the five firmware repos.

Writes local/release/repos/<repo>/docs (the site) and README.md (the repo page).
The docs folder is ready to commit as the GitHub Pages source.
"""
from pathlib import Path
import html
import html.parser
import re
import shutil
import struct
import sys
from glyphs import glyphify, glyph_css, BUTTONS

ROOT = Path(__file__).resolve().parents[2]
WWW = ROOT / "www"
OUT = ROOT / "local" / "release" / "repos"
MAIN = "https://ryan-specter.github.io/y2linux-vpod/"
KO_FI = "https://ko-fi.com/teamslide"
GET = MAIN + "get/#updater"
DISCORD_HREF = "https://discord.gg/zHrT2zrcek"
NEW_ISSUE = "https://github.com/ryan-specter/y2linux-vpod/issues/new"
TESTER_MD = ('**You are testing a brand new emulator.** vPod is a new iPod classic emulator, and Iridium is the Linux distribution that runs it on the Innioasis Y2. '
             'The software is still in development and can have bugs. '
             'Report an issue on [GitHub](' + NEW_ISSUE + '), or join the [Discord](' + DISCORD_HREF + ') and send a message.')
# The getting-started guide of each flavour on the main site.
GUIDE = {"repriseos-vpod": MAIN + "guide/repriseos/", "ipod-classic-vpod": MAIN + "guide/ipod-classic/", "rockbox-vpod": MAIN + "guide/rockbox/",
         "podbox-vpod": MAIN + "guide/podbox/", "rockpod-vpod": MAIN + "guide/rockpod/"}
# The Rockbox preview repository lives under the owner's account as Y2-Rockbox;
# the other flavours stay in the y1-community organisation.
GITHUB = {"rockbox-vpod": ("ryan-specter", "Y2-Rockbox")}
def gh_repo(repo):
    """(GitHub owner, repository name) for a flavour key."""
    return GITHUB.get(repo, ("y1-community", repo))
AGENTS = ('Claude, Antigravity, Freebuff and Grok Build')
EXPERIENCE = {
    "repriseos-vpod": "vpod-reprise",
    "rockbox-vpod": "vpod-rockbox",
    "podbox-vpod": "vpod-podbox",
    "rockpod-vpod": "vpod-rockpod",
    "ipod-classic-vpod": "vpod-classic",
}
BUILD_INPUT = {
    "repriseos-vpod": "--classic-reprise firmware/guest/classic-2.0.5/reprise.bin --classic-osos firmware/guest/classic-2.0.5/osos.bin --classic-rvx firmware/guest/classic-2.0.5/extensions",
    "rockbox-vpod": "--classic-rockbox firmware/.cache/ci-inputs/rockbox-ipod6g-4.0.zip",
    "podbox-vpod": "--classic-podbox firmware/.cache/ci-inputs/podbox-rockbox-ipod6g.zip",
    "rockpod-vpod": "--classic-rockpod firmware/.cache/ci-inputs/rockpod-rockbox-ipod6g.zip",
    "ipod-classic-vpod": "--classic-osos firmware/guest/classic-2.0.5/osos.bin",
}

FLAVOURS = [
    {
        "repo": "repriseos-vpod",
        "name": "RepriseOS",
        "tag": "0.5.5",
        "version": "RepriseOS 0.5.5",
        "colour": "pink",
        "title": "RepriseOS on the Innioasis Y2 with the vPod iPod Classic emulator",
        "h1": "The iPod, kept going.",
        "lead": "RepriseOS is iPod classic firmware. vPod, the iPod Classic emulator, runs it on the Innioasis Y2 on top of Iridium, the Linux distribution forked from Y2Linux.",
        "desc": "RepriseOS is iPod classic firmware. vPod, the iPod Classic emulator, runs it on the Y2 atop Iridium, the Linux distribution forked from Y2Linux.",
        "body": "RepriseOS builds on the iPod classic software with extra menu tools and extensions. This build carries the vPod extensions made for the Y2, including Wi-Fi, Bluetooth, YouTube Music, Credits and Get More, on the osos 2.0.5 base.",
        "inside": [
            "RepriseOS 0.5.5 for iPod classic hardware, run by vPod on the Y2.",
            "The vPod extensions: Wi-Fi, Bluetooth, YouTube Music, Credits and Get More.",
            "The osos 2.0.5 base firmware.",
        ],
        "video_html": '<section id="video"><div class="wrap two"><div><p class="kicker">Video</p><h2>Films need a little longer.</h2></div><div><p>RepriseOS opens a film on the Y2, but the picture stutters, and jumping to another place goes wrong. Rockbox plays films smoothly today.</p><p><a href="https://ryan-specter.github.io/y2linux-vpod/progress/#limits">Known problems today</a> says when that changes.</p></div></div></section>\n\n',
        "video_md": "## Video\n\nRepriseOS opens a film on the Y2, but the picture stutters, and jumping to another place goes wrong. Rockbox plays films smoothly today. [Known problems today](https://ryan-specter.github.io/y2linux-vpod/progress/#limits) says when that changes.\n\n",
        "credits": 'RepriseOS is made by its maintainers at <a href="https://repriseos.com">repriseos.com</a> and is not an official RepriseOS release.',
        "status": "This is a preview. We use it on our own Y2. The project website says what works and what still goes wrong.",
        "shots": [
            ("reprise/equalizer.png", "Equalizer settings in RepriseOS"),
            ("ytm.png", "YouTube Music through vPod on the Y2"),
            ("wheel/c-04.png", "Cover Flow on the iPod classic wheel"),
        ],
        "extra": '<p>Read about <a href="' + MAIN + 'repriseos/extensions/">the RepriseOS extensions on the Y2</a>, including the official catalog and the extensions made here.</p>',
        "sha": "1e01cdc29446b74769baddeb3eb5f4b2d3186259aa3ceab19cb03aee71936785",
    },
    {
        "repo": "rockbox-vpod",
        "name": "Rockbox",
        "tag": "4.0",
        "version": "Rockbox 4.0",
        "colour": "orange",
        "title": "Rockbox on the Innioasis Y2 with the vPod iPod Classic emulator",
        "h1": "Your iPod, your rules.",
        "lead": "Rockbox 4.0 is iPod classic firmware and the most feature-complete and stable Rockbox port for the Innioasis Y2, because it runs the stable iPod Classic Rockbox firmware itself. vPod, the iPod Classic emulator, runs it on the Y2 on top of Iridium, the Linux distribution forked from Y2Linux.",
        "desc": "Rockbox is open iPod classic firmware and the most feature-complete and stable Rockbox port for the Innioasis Y2, running the stable iPod Classic Rockbox firmware. vPod runs it on the Y2 atop Iridium.",
        "body": "Rockbox gives you folders, FLAC and Ogg, plugins and themes. This package carries the stable Rockbox 4.0 build for iPod Classic 6G, the most feature-complete and stable Rockbox port for the Y2, with vPod and Iridium underneath. It plays films, too.",
        "inside": [
            "Rockbox 4.0 for iPod classic 6G, run by vPod on the Y2.",
            "The most feature-complete and stable Rockbox port for the Y2, built on the stable iPod Classic Rockbox firmware.",
            "Iridium and vPod support underneath.",
            "Rockbox plugins and themes, with the limits listed in the release notes.",
            "A film player for MPEG files, the ones that end in .mpg.",
        ],
        "video_html": '<section id="video"><div class="wrap two"><div><p class="kicker">Video</p><h2>Films play too.</h2></div><div><p><strong>Rockbox plays MPEG films smoothly on the Y2, with picture and sound.</strong> Open the film in Files and choose Play from beginning.</p><p>Jumping to another place in a film isn’t confirmed on a player yet. <a href="https://ryan-specter.github.io/y2linux-vpod/progress/">What works so far</a> says when it is.</p></div></div></section>\n\n',
        "video_md": "## Video\n\n**Rockbox plays MPEG films smoothly on the Y2, with picture and sound.** Open the film in Files and choose Play from beginning. Jumping to another place in a film isn’t confirmed on a player yet. [What works so far](https://ryan-specter.github.io/y2linux-vpod/progress/) says when it is.\n\n",
        "credits": 'Rockbox is made by the Rockbox contributors at <a href="https://www.rockbox.org">rockbox.org</a>.',
        "status": "This is a preview, built from the stable Rockbox 4.0 for the iPod classic 6G. We use it on our own Y2. The project website says what works and what still goes wrong. Rockbox needs a card in Windows format (FAT32), and the set-up makes one.",
        "shots": [
            ("rockbox-audio.png", "Rockbox Now Playing"),
            ("video-rockbox-menu.png", "Rockbox’s film player: Play from beginning"),
            ("rockbox-plugins.png", "Our Bluetooth, Wi-Fi and YouTube Music pages in two themes"),
        ],
        "extra": '<p>Rockbox source and documentation: <a href="https://github.com/Rockbox/rockbox">Rockbox on GitHub</a>.</p>',
        "sha": "2f2e57e656c9c0c5a454f327af87a9edc20b7a1fd5720db5b8d244014198bc0b",
    },
    {
        "repo": "podbox-vpod",
        "name": "PodBox",
        "tag": "26.12.19",
        "version": "PodBox 26.12.19",
        "colour": "yellow",
        "title": "PodBox on the Innioasis Y2 with the vPod iPod Classic emulator",
        "h1": "Rockbox, with a different plan.",
        "lead": "PodBox is a Rockbox fork for iPod classic hardware. vPod, the iPod Classic emulator, runs it on the Innioasis Y2 on top of Iridium, the Linux distribution forked from Y2Linux.",
        "desc": "PodBox is a Rockbox fork for iPod classic hardware. vPod, the iPod Classic emulator, runs it on the Y2 atop Iridium, the Linux distribution forked from Y2Linux.",
        "body": "PodBox is made by <a href=\"https://github.com/anthonyfletcher/podbox\">Anthony Fletcher</a>. This package carries the latest PodBox iPod 6G build, with vPod and Iridium underneath.",
        "inside": [
            "PodBox build 261219 for iPod classic 6G, run by vPod on the Y2.",
            "Iridium and vPod support underneath.",
            "A Rockbox fork with its own layout and changes.",
        ],
        "credits": 'PodBox is made by <a href="https://github.com/anthonyfletcher/podbox">Anthony Fletcher</a> at <a href="https://github.com/anthonyfletcher/podbox">anthonyfletcher/podbox</a>.',
        "status": "This is a preview, built from the latest PodBox for the iPod classic 6G. It starts on the Y2, and not all of it has been tried there. The project website says what works and what still goes wrong.",
        "shots": [],
        "extra": '<p>PodBox source: <a href="https://github.com/anthonyfletcher/podbox">anthonyfletcher/podbox on GitHub</a>.</p>',
        "sha": "973120a951a4550c4e8ed05515f97bd76166236b23899d8168ab9de40a09ccc3",
    },
    {
        "repo": "rockpod-vpod",
        "name": "RockPod",
        "tag": "5.5",
        "version": "RockPod 5.5",
        "colour": "cyan",
        "title": "RockPod on the Innioasis Y2 with the vPod iPod Classic emulator",
        "h1": "Another take on the classic.",
        "lead": "RockPod is a Rockbox fork for iPod classic hardware. vPod, the iPod Classic emulator, runs it on the Innioasis Y2 on top of Iridium, the Linux distribution forked from Y2Linux.",
        "desc": "RockPod is a Rockbox fork for iPod classic hardware. vPod, the iPod Classic emulator, runs it on the Y2 atop Iridium, the Linux distribution forked from Y2Linux.",
        "body": "RockPod is made by <a href=\"https://github.com/nuxcodes/rockpod\">nuxcodes</a>. This package carries the RockPod 5.5 build, with vPod and Iridium underneath.",
        "inside": [
            "RockPod 5.5 for iPod classic 6G, run by vPod on the Y2.",
            "Iridium and vPod support underneath.",
            "A Rockbox fork with its own changes and look.",
        ],
        "credits": 'RockPod is made by <a href="https://github.com/nuxcodes/rockpod">nuxcodes</a> at <a href="https://github.com/nuxcodes/rockpod">nuxcodes/rockpod</a>.',
        "status": "This is a preview, built from RockPod 5.5. It starts on the Y2, and not all of it has been tried there. The project website says what works and what still goes wrong.",
        "shots": [],
        "extra": '<p>RockPod source: <a href="https://github.com/nuxcodes/rockpod">nuxcodes/rockpod on GitHub</a>.</p>',
        "sha": "cc2e0f16b0ead0bea99b6d09d88d430a4f30f9b5abc81cde75a9c898efced748",
    },
    {
        "repo": "ipod-classic-vpod",
        "name": "iPod classic",
        "tag": "2.0.5",
        "version": "iPod classic 2.0.5",
        "colour": "lime",
        "title": "iPod classic on the Innioasis Y2 with the vPod iPod Classic emulator",
        "h1": "Exactly as you left it.",
        "lead": "iPod classic 2.0.5 is Apple’s iPod classic firmware. vPod, the iPod Classic emulator, runs it on the Innioasis Y2 on top of Iridium, the Linux distribution forked from Y2Linux.",
        "desc": "iPod classic 2.0.5 is Apple’s iPod classic firmware. vPod, the iPod Classic emulator, runs it on the Y2 atop Iridium, the Linux distribution forked from Y2Linux.",
        "body": "The menu, the wheel, the clicker and the original iPod classic look. This build carries the Apple iPod classic 2.0.5 firmware for iPod classic hardware, with vPod and Iridium underneath.",
        "inside": [
            "Apple iPod classic 2.0.5 software, run by vPod on the Y2.",
            "The iPod classic menu, wheel and clicker.",
            "Iridium and vPod support underneath.",
        ],
        "credits": 'iPod classic software is made by Apple. This project is a hobby project with no tie to Apple or Innioasis.',
        "status": "This is a preview. It has run on the Y2, and nobody has told us yet how the newest package does. The project website says what works and what still goes wrong.",
        "shots": [
            ("wheel/music-0.png", "The Music menu on the iPod classic wheel"),
            ("classic-lock.png", "The iPod classic lock screen"),
            ("wheel/cf-open.png", "Cover Flow in iPod classic"),
        ],
        "extra": '',
        "sha": "117a8c7c1946ff8596a0d371cd54018452c4105ba3e8d19fa881c6ba0e291a49",
    },
]

CSS = r'''@font-face{font-family:"Source Sans 3";src:url(../assets/fonts/source-sans-3-latin.woff2) format("woff2");font-weight:400 700;font-style:normal;font-display:swap}
:root{--ink:#17130f;--paper:#fffdf7;--pink:#ffaccd;--lime:#b6ff5f;--cyan:#5ce1ff;--yellow:#ffdc33;--orange:#ff8a3d;--font:"Source Sans 3","Helvetica Neue",Arial,sans-serif}
*{box-sizing:border-box}
html{font-size:80%;scroll-behavior:smooth}
body{margin:0;background:var(--paper);color:var(--ink);font:400 1.125rem/1.45 var(--font);-webkit-font-smoothing:antialiased}
a{color:inherit;text-underline-offset:.16em;text-decoration-thickness:.08em}
:focus-visible{outline:2px solid currentColor;outline-offset:3px}
.skip{position:absolute;left:1rem;top:-5rem;z-index:9;background:var(--ink);color:var(--paper);padding:.6rem 1rem;border-radius:999px;font-weight:700;text-decoration:none}
.skip:focus{top:1rem}
.wrap{width:min(100% - 38px,864px);margin:0 auto}
.top{background:var(--ink);color:var(--paper);font-weight:700;font-size:.8rem;letter-spacing:.1em;text-transform:uppercase;padding:11px 0}
.top .wrap{display:flex;flex-wrap:wrap;gap:10px 24px;justify-content:space-between;align-items:center}
.top nav{display:flex;flex-wrap:wrap;gap:10px 18px}
.top a{text-decoration:none}
.top a:hover{text-decoration:underline}
.hero{background:var(--c,var(--yellow));padding:45px 0 51px;border-bottom:3px solid var(--ink)}
.kicker{font-weight:700;font-size:.8rem;letter-spacing:.14em;text-transform:uppercase;margin:0 0 14px}
h1{font-size:clamp(3rem,8.4vw,6.8rem);line-height:.88;letter-spacing:-.055em;font-weight:700;margin:0 0 21px;max-width:14ch}
.lead{font-size:clamp(1.3rem,2.6vw,2rem);line-height:1.16;max-width:40ch;margin:0 0 22px;font-weight:400}
.hero p.body{max-width:62ch;font-size:1.08rem;margin:0 0 21px}
.actions{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:0 0 13px}
.btn{display:inline-block;border:2px solid currentColor;border-radius:999px;padding:.72rem 1.3rem;font-weight:700;line-height:1.1;text-decoration:none}
.btn:hover{background:var(--ink);color:var(--paper)}
section{padding:48px 0;border-bottom:3px solid var(--ink)}
h2{font-size:clamp(2rem,4.6vw,3.5rem);line-height:.95;letter-spacing:-.04em;font-weight:700;margin:0 0 18px}
.two{display:grid;grid-template-columns:1fr 1fr;gap:22px 45px}
p{margin:0 0 1em}
.small{font-size:.9rem;line-height:1.45}
ul.clean{padding-left:0;list-style:none;margin:0}
ul.clean li{border-top:2px solid var(--ink);padding:10px 0;font-size:1.05rem}
ul.clean li:last-child{border-bottom:2px solid var(--ink)}
code{font-family:ui-monospace,SFMono-Regular,Menlo,monospace;font-size:.82em;overflow-wrap:anywhere}
.updater{background:var(--ink);color:var(--paper)}
.updater .kicker{color:var(--c,var(--yellow))}
.updater .btn:hover{background:var(--paper);color:var(--ink)}
.updater a{color:var(--paper)}
.updater ol{padding-left:1.35em;margin:0 0 1.3em}
.updater li{margin-bottom:.5em}
.shots{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:16px;margin-top:21px}
.shots figure{margin:0}
.shots img{width:100%;height:auto;display:block;border:2px solid var(--ink);border-radius:11px;background:#000}
.shots figcaption{font-size:.84rem;margin-top:8px}
.shots.two-shots{grid-template-columns:repeat(2,minmax(0,1fr));max-width:608px}
footer{background:var(--ink);color:var(--paper);padding:30px 0 38px;font-size:.94rem}
footer p{max-width:78ch}
footer a{color:var(--paper)}
@media(max-width:608px){body{font-size:1.08rem}.two{grid-template-columns:1fr}.shots,.shots.two-shots{grid-template-columns:1fr}.hero{padding:32px 0 37px}section{padding:34px 0}}
@media(prefers-reduced-motion:reduce){html{scroll-behavior:auto}}
@media(prefers-color-scheme:dark){
:root{color-scheme:dark}
body{background:#0f1115;color:#f2f4f7}
section,ul.clean li{border-color:#f2f4f7}
.shots img{border-color:#f2f4f7}
.hero{color:var(--ink)}
}
''' + glyph_css('')


def esc(text):
    return html.escape(text, quote=True)


ROCKBOX_FLAVOURS = ("rockbox-vpod", "podbox-vpod", "rockpod-vpod")


def quick_menu_html(f):
    repo = f["repo"]
    wip = ""
    if repo in ROCKBOX_FLAVOURS:
        extra = ""
        if repo == "podbox-vpod":
            extra = " PodBox 26.12.19 has no Rockbox plugin loader, so it cannot show Rockbox plugins or <code>.rock</code> add-ons at all."
        wip = ('<p><strong>Bluetooth and Wi-Fi add-ons are a work in progress.</strong> '
               'On Rockbox and its forks, the Bluetooth and Wi-Fi add-ons are preview versions. '
               'They can change, and not every build carries every part yet.' + extra + '</p>')
    return ('<section id="quick-menu"><div class="wrap two">\n'
            '<div><p class="kicker">Every firmware</p><h2>The Quick&nbsp;Menu.</h2></div>\n'
            '<div>' + wip + '<p><strong>Bluetooth, Wi-Fi, FM Radio and Audio Output settings are always close.</strong> '
            'Hold <strong>Power</strong> for 0.5 s (with or without releasing) at any time on any screen on any firmware (RepriseOS, Rockbox, iPod classic, PodBox or RockPod) to open the Quick Menu. '
            'Turn off <strong>Hold Power for Quick Menu</strong> in <strong>Quick Menu &gt; Advanced</strong> to restore <strong>Menu/Back + Select/OK</strong>. '
            'Press Menu/Back to close it without stopping your music.</p>'
            '<p><strong>Power and Hold.</strong> The Y2 has no separate Hold switch. A short press of Power turns Hold on or off on a lit screen. '
            'While Hold is on, the wheel and buttons are ignored, holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top, and music keeps playing. '
            'On a dark screen, Power only wakes the screen; press it again while lit to unlock. Hold Power for about 10 seconds to restart the Y2.</p>'
            '<p><strong>FM Radio</strong> runs in <strong>Alt</strong> mode (Iridium Classic Radio player) and <strong>On</strong> mode (native RepriseOS Radio screen) with 3.5 mm headphones plugged in, plus Online Station Info. Voice recording is not supported yet. <a href="' + MAIN + 'ipod-classic/#not-yet">Read where both stand</a>.</p></div>\n'
            '</div></section>\n\n')


def quick_menu_md(f):
    repo = f["repo"]
    lines = ["## The Quick Menu on every firmware", ""]
    if repo in ROCKBOX_FLAVOURS:
        extra = ""
        if repo == "podbox-vpod":
            extra = " PodBox 26.12.19 has no Rockbox plugin loader, so it cannot show Rockbox plugins or `.rock` add-ons at all."
        lines += ["**Bluetooth and Wi-Fi add-ons are a work in progress.** On Rockbox and its forks, the Bluetooth and Wi-Fi add-ons are preview versions. They can change, and not every build carries every part yet." + extra, ""]
    lines += ["**Bluetooth, Wi-Fi, FM Radio and Audio Output settings are always close.** Hold **Power** for 0.5 s (with or without releasing) at any time on any screen on any firmware (RepriseOS, Rockbox, iPod classic, PodBox or RockPod) to open the Quick Menu. Turn off **Hold Power for Quick Menu** in **Quick Menu > Advanced** to restore **Menu/Back + Select/OK**. Press Menu/Back to close it without stopping your music.", "",
              "**Power and Hold.** The Y2 has no separate Hold switch. A short press of **Power** turns Hold on or off on a lit screen. While Hold is on, the wheel and buttons are ignored, holding Power for 0.5 s opens the Quick Menu with an <strong>Unlock</strong> row at the top, and music keeps playing. On a dark screen, Power only wakes the screen; press it again while lit to unlock. Hold Power for about 10 seconds to restart the Y2.", "",
              "**FM Radio** runs in **Alt** mode (Iridium Classic Radio player) and **On** mode (native RepriseOS Radio screen) with 3.5 mm headphones plugged in, plus Online Station Info. Voice recording is not supported yet. See [where both stand](" + MAIN + "ipod-classic/#not-yet).", ""]
    return "\n".join(lines)


def build_site(f, docs):
    owner, gh_name = gh_repo(f["repo"])
    repo_url = "https://github.com/%s/%s" % (owner, gh_name)
    release_url = repo_url + "/releases/tag/" + f["tag"]
    shots = f["shots"]
    shot_html = ""
    if shots:
        figs = []
        for rel, alt in shots:
            src_path = WWW / "assets" / rel
            dest = docs / "assets" / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_path, dest)
            hdr = src_path.read_bytes()[:24]
            assert hdr[:8] == b"\x89PNG\r\n\x1a\n", f"expected PNG: {src_path}"
            w, h = struct.unpack(">II", hdr[16:24])
            figs.append('<figure><img src="assets/%s" alt="%s" width="%d" height="%d" loading="lazy"><figcaption>%s</figcaption></figure>'
                        % (rel, alt, w, h, alt))
        shot_html = '<section id="shots"><div class="wrap"><p class="kicker">On the screen</p><h2>What it looks like.</h2><div class="shots%s">%s</div></div></section>' % (
            " two-shots" if len(shots) == 2 else "", "".join(figs))
    inside = "".join("<li>%s</li>" % esc(x) for x in f["inside"])
    video_html = f.get("video_html", "")
    video_md = f.get("video_md", "")
    site_url = "https://%s.github.io/%s/" % (owner, gh_name)
    name_esc = esc(f["name"])
    in_updater = f["repo"] in ("repriseos-vpod", "rockbox-vpod")
    get_it_label = "Get it in Innioasis Updater" if in_updater else "Get this preview"
    other_links = ('<a href="https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19">PodBox</a>, '
                   '<a href="https://github.com/y1-community/rockpod-vpod/releases/tag/5.5">RockPod</a>, '
                   '<a href="https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5">iPod classic</a> and '
                   '<a href="https://github.com/ryan-specter/y2linux-vpod/releases/tag/v0.10.0">Iridium Full</a>')
    if in_updater:
        updater_small = ('Preview development build. Not a finished public release. You are testing a brand new emulator. '
                         + name_esc + ' preview release is available for the Innioasis Y2 in Innioasis Updater CE. '
                         'Report an issue on <a href="' + NEW_ISSUE + '">GitHub</a>, or join the <a href="' + DISCORD_HREF + '">Discord</a>.')
        updater_heading = "Get it in Innioasis&nbsp;Updater."
        updater_steps = ('<ol><li>Take the microSD card out of the Y2.</li>\n'
                         '<li>Connect your Y2 to your computer and open <strong>Innioasis Updater CE</strong>.</li>\n'
                         '<li>Choose <strong>' + name_esc + '</strong> in the firmware list for Y2.</li>\n'
                         '<li>Click <strong>Install</strong> and leave the cable alone until the player has started.</li>\n'
                         '<li>Read <a href="' + GUIDE[f["repo"]] + '#card">what happens to the card</a>, then put it in and follow the questions.</li></ol>')
        updater_actions = ('<p class="actions"><a class="btn" href="' + release_url + '">Preview release</a> '
                           '<a class="btn" href="' + MAIN + 'get/#preview">All preview builds</a></p>')
        updater_note = ('<p class="small"><strong>' + name_esc + ' preview release is available for the Innioasis Y2 in Innioasis Updater CE.</strong> '
                        'Preview builds for ' + other_links + ' are on GitHub. More firmwares will land in Updater CE in the future.</p>')
        md_small = (name_esc + ' preview release is available for the Innioasis Y2 in Innioasis Updater CE. Preview development build. Not a finished public release. '
                    'You are testing a brand new emulator. Report an issue on [GitHub](' + NEW_ISSUE + '), or join the [Discord](' + DISCORD_HREF + ').')
        md_heading = 'Get it in Innioasis Updater'
        md_steps = ('1. Take the microSD card out of the Y2.\n'
                    '2. Connect your Y2 to your computer and open Innioasis Updater CE.\n'
                    '3. Choose ' + f["name"] + ' in the firmware list for Y2.\n'
                    '4. Click Install and leave the cable alone until the player has started.\n'
                    '5. Read [what happens to the card](' + GUIDE[f["repo"]] + '#card), then put it in and follow the questions. Select is Choose a Network. Menu is Don\'t connect. If it offers newer software, Menu is Use this version. A failed download offers Try Again.\n\n'
                    '**RepriseOS and Rockbox preview releases are available for the Y2 in Innioasis Updater CE now.** '
                    'Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub; more firmwares will land in Updater CE in the future.')
    else:
        updater_small = ('Preview development build. Not a finished public release. This preview is on GitHub. You are testing a brand new emulator. '
                         'RepriseOS and Rockbox preview releases are available for the Innioasis Y2 in Innioasis Updater CE now; more firmwares will land in Updater CE later. '
                         'Report an issue on <a href="' + NEW_ISSUE + '">GitHub</a>, or join the <a href="' + DISCORD_HREF + '">Discord</a>.')
        updater_heading = "Get this&nbsp;preview."
        updater_steps = ('<p><strong>This preview is on GitHub.</strong> ' + name_esc + ' is not in Innioasis Updater CE yet. '
                         'RepriseOS and Rockbox preview releases are available for the Y2 in Innioasis Updater CE now. '
                         'Download this preview from its release below; more firmwares will land in Updater CE later.</p>')
        updater_actions = ('<p class="actions"><a class="btn" href="' + release_url + '">Preview release</a> '
                           '<a class="btn" href="https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5">RepriseOS preview</a> '
                           '<a class="btn" href="https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0">Rockbox preview</a> '
                           '<a class="btn" href="' + MAIN + 'get/#preview">All preview builds</a></p>')
        updater_note = ''
        md_small = ('Preview development build. Not a finished public release. This preview is on GitHub; RepriseOS and Rockbox preview releases are available for the Y2 in Innioasis Updater CE now, and more firmwares will land there later. '
                    'You are testing a brand new emulator. Report an issue on [GitHub](' + NEW_ISSUE + '), or join the [Discord](' + DISCORD_HREF + ').')
        md_heading = 'Get this preview'
        md_steps = ('**This preview is on GitHub.** ' + f["name"] + ' is not in Innioasis Updater CE yet. '
                    'RepriseOS and Rockbox preview releases are available for the Y2 in Innioasis Updater CE now. '
                    'Download this preview from its release: ' + release_url + '\n\n'
                    'More firmwares will land in Innioasis Updater CE in the future. Preview builds for PodBox, RockPod, iPod classic and Iridium Full are on GitHub (see the main site).')
    updater_intro = " Innioasis Updater CE installs it for you." if in_updater else ""
    html = '''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>%(title)s</title>
<meta name="description" content="%(desc)s">
<link rel="canonical" href="%(site_url)s">
<meta property="og:type" content="website">
<meta property="og:site_name" content="Iridium and vPod">
<meta property="og:title" content="%(title)s">
<meta property="og:description" content="%(desc)s">
<meta property="og:url" content="%(site_url)s">
<meta name="twitter:card" content="summary">
<meta name="twitter:title" content="%(title)s">
<meta name="twitter:description" content="%(desc)s">
<link rel="stylesheet" href="assets/mini.css">
</head>
<body style="--c:var(--%(colour)s)">
<a class="skip" href="#main">Skip to the story</a>
<header class="top"><div class="wrap">
<a href="%(main)s">Iridium and vPod</a>
<nav><a href="#get-it">%(get_it_label)s</a><a href="#preview">Preview build</a><a href="%(main)sget/">All firmware</a></nav>
</div></header>
<main id="main">
<section class="hero"><div class="wrap">
<p class="kicker">%(name)s / iPod classic firmware for the Innioasis Y2</p>
<h1>%(h1)s</h1>
<p class="lead">%(lead)s</p>
<p class="body">%(body)s</p>
<p class="small"><strong>Choose your firmware.</strong> This is one of the iPod Classic firmwares available to install on an Innioasis Y2. The project is for running the iPod Classic firmware you choose, and this page covers the %(name)s choice.</p>
<p class="small"><strong>What is vPod?</strong> vPod is an iPod Classic emulator: an iPod emulator for the Innioasis Y2. <strong>What is Iridium?</strong> Iridium is the Linux distribution forked from <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a> that runs it on the Innioasis Y2. <a href="%(main)show-it-was-built/">Read the technical story for developers</a>.</p>
<p class="actions"><a class="btn" href="%(release_url)s">Preview release</a><a class="btn" href="%(issues)s">Report issues</a><a class="btn" href="%(main)sget/#preview">All preview builds</a><a class="btn" href="#get-it">%(get_it_label)s</a></p>
<p class="small">%(updater_small)s</p>
</div></section>

%(quick_menu)s%(video_html)s<section class="updater" id="get-it"><div class="wrap two">
<div><p class="kicker">iPod classic firmware on your Y2</p><h2>%(updater_heading)s</h2></div>
<div>
<p><strong>This is iPod classic firmware.</strong> %(name)s is made for iPod classic hardware. vPod is the iPod Classic emulator that runs it on your Innioasis Y2, on top of Iridium, the Linux distribution forked from Y2Linux.%(updater_intro)s</p>
<p><strong>The card goes in last.</strong> Take the microSD card out, install %(name)s, and put the card in when the player has started and asks for it. A new card is erased and divided in two: one part for your iPod, one for the programs of the player’s own Linux. Copy your files off it first. A card that already holds a vPod is kept as it is. <a href="%(guide)s#card">What happens to the card</a>. Select is Choose a Network. Menu is Don't connect.</p>
%(updater_steps)s
%(updater_actions)s
%(updater_note)s
</div>
</div></section>

<section><div class="wrap two">
<div><p class="kicker">What is inside</p><h2>%(version)s.</h2></div>
<div><ul class="clean">%(inside)s</ul>%(extra)s</div>
</div></section>

%(shots)s

<section id="preview"><div class="wrap two">
<div><p class="kicker">Preview development build</p><h2>For testers.</h2></div>
<div>
<p><strong>You are testing a brand new emulator.</strong> vPod is a new iPod classic emulator, and Iridium is the Linux distribution that runs it on the Innioasis Y2. The software is still in development and can have bugs. Report an issue on <a href="%(issues)s">GitHub</a>, or join the <a href="%(discord)s">Discord</a> and send a message.</p>
<p>%(status)s</p>
<p class="actions"><a class="btn" href="%(release_url)s">Open the %(version)s release</a> <a class="btn" href="%(issues)s">Report issues</a> <a class="btn" href="%(main)sget/#preview">All preview builds</a></p>
<p class="small">File: <code>rom_y2.zip</code>. SHA-256: <code>%(sha)s</code>. Copy your music and files off the card first, and take it out. Put it in when the player has started, then follow the questions. Select is Choose a Network. Menu is Don't connect. If it offers newer software, Menu is Use this version. Later, Settings, Reset, Set up again runs those questions and keeps the music.</p>
<p class="small">Discord: <a href="https://discord.gg/zHrT2zrcek">Innioasis / Timmkoo mod community</a>. <a href="%(get)s">Read the full Innioasis Updater steps on the main site</a>.</p>
</div>
</div></section>
</main>
<footer><div class="wrap">
<p><strong><a href="%(main)s">Iridium and vPod</a></strong></p>
<p><strong>vPod is an iPod Classic emulator: an iPod emulator for the Innioasis Y2.</strong> Iridium is the Linux distribution, forked from <a href="https://github.com/SchulzCode/Y2Linux">Y2Linux</a>, that runs it on the Innioasis Y2.</p>
<p>Built by <a href="%(kofi)s">Ryan Specter</a> with agentic development tools %(agents)s. %(credits)s</p>
<p><a href="%(repo_url)s">Repository</a> / <a href="%(release_url)s">Preview release</a> / <a href="%(main)sget/">How to get it</a> / <a href="%(main)srepriseos/extensions/">Extensions</a> / <a href="%(main)sdevelopers/">For developers</a> / <a href="%(main)show-it-was-built/">How it was made</a> / <a href="%(main)sclassy/">Classy compared</a> / <a href="%(main)scost/">iPod restomod cost</a> / <a href="%(kofi)s">Support on Ko-fi</a></p>
</div></footer>
</body>
</html>
''' % {
        "title": esc(f["title"]), "lead": esc(f["lead"]), "desc": esc(f["desc"]), "main": MAIN, "colour": f["colour"],
        "name": esc(f["name"]), "h1": esc(f["h1"]), "body": f["body"], "release_url": release_url,
        "guide": GUIDE[f["repo"]], "get": GET, "version": esc(f["version"]), "inside": inside, "extra": f["extra"],
        "shots": shot_html, "status": f["status"], "sha": f["sha"], "kofi": KO_FI,
        "agents": AGENTS, "credits": f["credits"], "repo_url": repo_url,
        "quick_menu": quick_menu_html(f), "quick_md": quick_menu_md(f), "video_html": video_html, "video_md": video_md,
        "issues": NEW_ISSUE, "discord": DISCORD_HREF,
        "site_url": site_url,
        "updater_small": updater_small, "updater_heading": updater_heading,
        "updater_steps": updater_steps, "updater_actions": updater_actions,
        "updater_note": updater_note, "get_it_label": get_it_label, "updater_intro": updater_intro,
    }
    (docs / "index.html").write_text(glyphify(html), encoding="utf-8")
    (docs / "sitemap.xml").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
        '  <url><loc>%s</loc></url>\n</urlset>\n' % site_url, encoding="utf-8")
    (docs / "robots.txt").write_text(
        'User-agent: *\nAllow: /\n\nSitemap: %ssitemap.xml\n' % site_url, encoding="utf-8")

    exp = EXPERIENCE[f["repo"]]
    build_md = '''## Build this zip yourself

The zip is built from the main [vPod Linux tree](https://github.com/ryan-specter/y2linux-vpod). Every flavour uses the same host tools, runner, extensions and addons; only the curated firmware and the inputs below change.

**Dependencies.** A Linux machine (or Docker, or Colima on macOS), Python 3.11 or later, `git`, `curl`, `unzip`, GNU `make`, the ARM cross compiler (`arm-linux-gnueabihf-gcc`, `arm-linux-gnueabihf-objcopy`, `arm-linux-gnueabihf-nm`), and e2fsprogs (`debugfs`, `e2fsck`, `mke2fs`). About 4 GB of free disk space is enough for one flavour. Firmware images and large inputs stay outside git.

```sh
git clone https://github.com/ryan-specter/y2linux-vpod.git
cd y2linux-vpod
# Y2Linux 1.0 Beta 9.3.73, radio firmware, Rockbox/PodBox/RockPod and Classic inputs
tools/fetch-first-install-inputs baseline-326
# ARM binaries, host tools, RVX extensions and Rockbox plugin builds (Linux with the cross compiler)
CROSS=arm-linux-gnueabihf- tools/build-poc.sh
tools/build-rvx --sdk firmware/.cache/rvx-sdk/repriseos-rvx-sdk-2.21.0 \\
  firmware/rvx/extension-manager
make -C firmware/rockbox-plugins rocks
# Pack our own extensions, Linux payloads and Rockbox add-ons into repriseOS-extensions/packages/
python3 tools/pack-own-extensions
# Build this flavour (output: firmware/out/%(output)s)
python3 firmware/make-flash-package.py --experience %(exp)s \\
  --release firmware/.cache/ci-inputs/y2linux/Y2Linux-1.0.0-beta.9.3.73-first-install \\
  --radio-firmware firmware/.cache/ci-inputs/radiofw \\
  %(inputs)s \\
  --no-owner-key --out firmware/out
```

Rename the built `<package>.zip` to `rom_y2.zip` when publishing it as a GitHub release asset for Innioasis Updater CE. The package folder also contains `MT6582_Android_scatter.txt` for SP Flash Tool (use **Download Only**) and `flash-mtkclient.py` for `mtkclient`.

The builder reads every firmware payload from the tree or the fetched inputs: the Classic 2.0.5 OS and firmware partition, the RepriseOS body and its RVX extensions, the Rockbox family zips, the reviewed radio firmware and the pinned Y2Linux release. It also stages `repriseOS-extensions/packages/` into `/data/podium/own-extensions/`, so every zip carries our own extension catalog, Linux payloads and Rockbox add-ons offline. `--classic-fw` defaults to the file `tools/fetch-classic-firmware` verifies. To bundle a different Classic firmware, use `firmware/iridium-build.py` or `firmware/make-flash-package.py` with `--osos` and `--firmware` (and `--identity`); the full options are in `docs/EXPERIENCES.md`, `docs/CLASSIC-REPRISE.md`, `docs/EXTENSIONS.md` and `docs/PREVIEW.md`.

## Contribute and keep flavours aligned

- Make generic improvements upstream in [ryan-specter/y2linux-vpod](https://github.com/ryan-specter/y2linux-vpod). Do not fork the runner, host tools or shared extensions inside a flavour repository.
- Firmware-specific behaviour belongs in that firmware project, or in an ordinary extension/addon using the documented Linux bridge (`docs/IRIDIUM-REPRISE-BRIDGE.md` for RepriseOS, the Rockbox plugin API for Rockbox forks). The host does not patch a firmware's core.
- Keep all bundled extensions and addons at the same latest revision in every flavour. A fix for one firmware must be checked against the others before release.
- Official RepriseOS extensions come from the same catalog the RepriseOS Installer desktop app reads (`https://raw.githubusercontent.com/RepriseOS/extensions/catalog/catalog-v2.json`). Homebrew apps and games come from the same homebrew catalog the desktop app reads (`https://raw.githubusercontent.com/RepriseOS/homebrew/catalog/catalog-v1.json`). Our own extensions are packaged in `repriseOS-extensions/packages/` in this tree (primary) and the `y1-community/y2linux-vpod` mirror; they are not in either official catalog.
- An extension release may carry a Linux payload (a rootfs tar.gz) for programs, scripts and dependencies. It self-stages with the extension, restores after a rootfs update and backs up replaced files. Rockbox add-ons are staged into each `.rockbox` profile that has a plugin loader (native plugins when the build's plugin ABI matches Rockbox 4.0, otherwise generated hypercall plugins). PodBox 26.12.19 has no plugin loader, so its host menu is reachable with Menu/Back + Select/OK only. The Bluetooth and Wi-Fi add-ons are a work in progress; Bluetooth, Wi-Fi and Audio Output settings are always in the Quick Menu on every firmware.
- Get More > Update Extensions (RepriseOS), Iridium Get More and the Quick Menu update every installed extension, Linux payload and Rockbox add-on. The backend is `iridium-install --update-all` (bridge op 40 and runner op 40).
- Click-wheel game zips download from `games/clickwheel-games` in [ryan-specter/y2linux-vpod](https://github.com/ryan-specter/y2linux-vpod), with [y1-community/y2linux-vpod](https://github.com/y1-community/y2linux-vpod) as the fallback.
- Report issues and open pull requests in the main project; a flavour repo only carries its release asset, site and this README. Full extension, payload, Rockbox add-on and release docs are in `docs/EXTENSIONS.md`, `docs/EXPERIENCES.md` and `docs/PREVIEW.md` in the main tree, and on the [developer page](https://ryan-specter.github.io/y2linux-vpod/developers/).
''' % {
        "exp": exp, "inputs": BUILD_INPUT[f["repo"]],
        "output": "<Package>-1.0.0-beta.9.3.73-r1-first-flash.zip",
    }
    readme = '''# %(title)s

%(lead)s

**%(updater_md_small)s**

%(tester_md)s

- Small site: %(site_url)s
- Preview release and `rom_y2.zip`: %(release_url)s
- SHA-256 of `rom_y2.zip`: `%(sha)s`
- Main project, documentation and progress: %(main)s
- How to get it and all preview builds: %(main)sget/#preview
- For developers: %(main)sdevelopers/
- Extension repository, Linux payloads and Update Extensions: https://github.com/ryan-specter/y2linux-vpod/blob/main/docs/EXTENSIONS.md
- How it was made: %(main)show-it-was-built/

## %(updater_md_heading)s

**This is iPod classic firmware.** %(name)s is made for iPod classic hardware. vPod is the iPod Classic emulator that runs it on your Innioasis Y2, on top of Iridium, the Linux distribution forked from Y2Linux.

%(updater_md_steps)s

**The card goes in last.** Take the microSD card out, install %(name)s, and put the card in when the player has started and asks for it. A new card is erased and divided in two: one part for your iPod, one for the programs of the player’s own Linux. Copy your files off it first. A card that already holds a vPod is kept as it is. To run the questions again later, open Iridium Settings, Reset, Set up again. That keeps the music.

%(quick_md)s%(video_md)s## What is inside

%(inside_md)s

%(build_md)s

## Status

%(status)s

%(credits_md)s

Built by [Ryan Specter](%(kofi)s) with agentic development tools %(agents)s.
''' % {
        "title": f["title"], "lead": f["lead"], "repo": f["repo"], "release_url": release_url, "site_url": site_url,
        "sha": f["sha"], "main": MAIN, "name": f["name"],
        "inside_md": "\n".join("- " + x for x in f["inside"]),
        "build_md": build_md,
        "status": f["status"], "kofi": KO_FI, "agents": AGENTS,
        "credits_md": f["credits"], "quick_md": quick_menu_md(f), "video_md": video_md,
        "updater_md_small": md_small, "updater_md_heading": md_heading,
        "updater_md_steps": md_steps, "tester_md": TESTER_MD,
    }
    (docs.parent / "README.md").write_text(readme, encoding="utf-8")


def check(out_dir=OUT):
    """Validate all five generated mini-sites under out_dir."""
    errors = []
    for f in FLAVOURS:
        repo = f["repo"]
        base = out_dir / repo
        docs = base / "docs"
        expected_url = "https://%s.github.io/%s/" % gh_repo(repo)
        req = [docs / "index.html", docs / "assets" / "mini.css", docs / "sitemap.xml", docs / "robots.txt", base / "README.md"]
        missing = [p for p in req if not p.is_file()]
        for p in missing:
            errors.append(f"{repo}: missing {p.relative_to(base)}")
        if missing:
            continue
        for p in (docs / "index.html", docs / "assets" / "mini.css", base / "README.md"):
            txt = p.read_text(encoding="utf-8")
            for bad in ("\u2014", "\u2013", "&mdash;", "&ndash;"):
                if bad in txt:
                    errors.append(f"{repo}/{p.relative_to(base)}: forbidden dash {bad!r}")

        class MiniCheck(html.parser.HTMLParser):
            def __init__(self):
                super().__init__(convert_charrefs=True)
                self.ids, self.links, self.imgs = set(), [], []
                self.h_depth, self.bad_h = 0, False
                self.has_skip, self.has_main = False, False
                self.canonical, self.og_url = None, None
            def handle_starttag(self, tag, attrs):
                a = dict(attrs)
                if a.get("id"):
                    self.ids.add(a["id"])
                    if tag == "main" and a["id"] == "main":
                        self.has_main = True
                if tag in ("h1", "h2", "h3"):
                    self.h_depth += 1
                if self.h_depth > 0 and tag == "span" and "ug" in a.get("class", "").split():
                    self.bad_h = True
                if tag == "a" and a.get("href") == "#main":
                    self.has_skip = True
                if tag in ("a", "link") and "href" in a:
                    self.links.append(a["href"])
                if tag == "img":
                    self.imgs.append(a)
                if tag == "link" and a.get("rel") == "canonical":
                    self.canonical = a.get("href")
                if tag == "meta" and a.get("property") == "og:url":
                    self.og_url = a.get("content")
            def handle_endtag(self, tag):
                if tag in ("h1", "h2", "h3") and self.h_depth > 0:
                    self.h_depth -= 1

        mc = MiniCheck()
        mc.feed((docs / "index.html").read_text(encoding="utf-8"))
        if not (mc.has_skip and mc.has_main):
            errors.append(f"{repo}: missing skip link or #main")
        if mc.bad_h:
            errors.append(f"{repo}: heading contains button glyph")
        if mc.canonical != expected_url or mc.og_url != expected_url:
            errors.append(f"{repo}: canonical/og:url mismatch ({mc.canonical!r}, {mc.og_url!r})")
        for href in mc.links:
            if href.startswith(("http://", "https://", "mailto:", "data:")):
                continue
            if href.startswith("#"):
                if href[1:] not in mc.ids:
                    errors.append(f"{repo}: missing fragment {href}")
            else:
                tgt = docs / href.split("#")[0].split("?")[0]
                if not tgt.exists():
                    errors.append(f"{repo}: missing local target {href}")
        for img in mc.imgs:
            if not img.get("alt", "").strip():
                errors.append(f"{repo}: image missing alt: {img.get('src', '?')}")
            src = img.get("src", "").split("#")[0].split("?")[0]
            tp = docs / src
            if not tp.is_file():
                errors.append(f"{repo}: missing image {src}")
            elif src.lower().endswith(".png"):
                hdr = tp.read_bytes()[:24]
                if len(hdr) < 24 or hdr[:8] != b"\x89PNG\r\n\x1a\n":
                    errors.append(f"{repo}: invalid or truncated PNG {src}")
                else:
                    w, h = struct.unpack(">II", hdr[16:24])
                    if str(w) != img.get("width") or str(h) != img.get("height"):
                        errors.append(f"{repo}: PNG size mismatch {src} ({img.get('width')}x{img.get('height')} != {w}x{h})")
        assets_dir = (docs / "assets").resolve()
        css_txt = (assets_dir / "mini.css").read_text(encoding="utf-8")
        for ref in re.findall(r'url\(["\']?([^"\')]+)["\']?\)', css_txt):
            if ref.startswith(("http://", "https://", "data:")):
                continue
            target = (assets_dir / ref.split("#")[0].split("?")[0]).resolve()
            if not target.is_relative_to(assets_dir) or not target.is_file():
                errors.append(f"{repo}: missing css asset {ref}")
        sm = (docs / "sitemap.xml").read_text(encoding="utf-8")
        if f"<loc>{expected_url}</loc>" not in sm:
            errors.append(f"{repo}: sitemap.xml missing {expected_url}")
        rb = (docs / "robots.txt").read_text(encoding="utf-8")
        if f"Sitemap: {expected_url}sitemap.xml" not in rb:
            errors.append(f"{repo}: robots.txt missing sitemap")
    if errors:
        for e in errors:
            print("FAIL", e)
        return 1
    print("mini-sites: ok, %d repos" % len(FLAVOURS))
    return 0


def main():
    if OUT.exists():
        shutil.rmtree(OUT)
    for f in FLAVOURS:
        base = OUT / f["repo"]
        docs = base / "docs"
        (docs / "assets" / "fonts").mkdir(parents=True, exist_ok=True)
        (docs / "assets" / "mini.css").write_text(CSS, encoding="utf-8")
        for file, _, _ in BUTTONS.values():
            shutil.copy2(WWW / "assets" / file, docs / "assets" / file)
        for font in ("source-sans-3-latin.woff2", "source-sans-3-latin-ext.woff2"):
            shutil.copy2(WWW / "assets" / "fonts" / font, docs / "assets" / "fonts" / font)
        build_site(f, docs)
        print("built", f["repo"])


if __name__ == "__main__":
    args = sys.argv[1:]
    if not args:
        main()
    elif args == ["--check"]:
        sys.exit(check())
    elif args in (["-h"], ["--help"]):
        print("usage: mini-sites.py [--check]")
    else:
        print("usage: mini-sites.py [--check]", file=sys.stderr)
        sys.exit(2)
