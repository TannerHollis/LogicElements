"""Writes the guide as a website, one page per chapter. build.py calls it, and hands over the chapters that it has read."""

from __future__ import annotations

import html
import json
import re
import shutil
from pathlib import Path

HERE = Path(__file__).resolve().parent
GUIDE = HERE.parent
CODE = "https://github.com/TannerHollis/LogicElements"
ADDRESS = "https://tannerhollis.github.io/LogicElements/"
ABOUT = "How a circuit becomes bytes, how a small virtual machine runs it, and how to check the result."

# Runs before the page is drawn, so that it doesn't flash in the wrong colors
THEME = "try{var t=localStorage.getItem('theme');if(t)document.documentElement.dataset.theme=t}catch(e){}"


def plain(text: str) -> str:
    """HTML as text for the search and for descriptions."""
    text = re.sub(r"<svg.*?</svg>|<math.*?</math>", " ", text, flags=re.S)
    text = re.sub(r"</(?:p|li|td|th|tr|div|h\d|pre)>|<br>", " ", text)
    return re.sub(r"\s+", " ", html.unescape(re.sub(r"<[^>]+>", "", text))).strip()


def file_name(key: str) -> str:
    """13-port-a-board becomes port-a-board.html, so that an address stays the same if the number changes."""
    return key.partition("-")[2] + ".html"


def label(chapter) -> str:
    return f"Chapter {chapter.label}" if chapter.label.isdigit() else f"Appendix {chapter.label}"


def mark_rows(body: str) -> str:
    """Gives each row of a table a name, so that the search can lead to one element, command, or term."""
    seen: set[str] = set()

    def name(m: re.Match[str]) -> str:
        words = re.sub(r"[^a-z0-9]+", "-", plain(m.group(2)).lower()).strip("-")[:48]
        if not words:
            return m.group()
        unique, n = words, 2
        while unique in seen:
            unique, n = f"{words}-{n}", n + 1
        seen.add(unique)
        return f'<tr id="row-{unique}"><td{m.group(1)}>{m.group(2)}</td>'

    return re.sub(r"<tr><td([^>]*)>(.*?)</td>", name, body, flags=re.S)


def web_body(chapter, chapters) -> str:
    """The body of a chapter, changed from one long document to a page of its own."""
    files = {c.key: file_name(c.key) for c in chapters}
    body = chapter.body.replace(f'id="{chapter.key}--', 'id="')

    def link(m: re.Match[str]) -> str:
        key, _, anchor = m.group(1).partition("--")
        if key not in files:
            return m.group()
        page = "" if key == chapter.key and anchor else files[key]
        return f'href="{page}{"#" + anchor if anchor else ""}"'

    body = re.sub(r'href="#([^"]+)"', link, body)
    if not chapter.label.isdigit():
        body = mark_rows(body)
    body = re.sub(r'(<h([23]) id="([^"]+)">.*?)(</h\2>)', r'\1<a class="here" href="#\3" aria-label="Link to this section">#</a>\4', body, flags=re.S)
    body = re.sub(r"(<table class=.*?</table>)", r'<div class="wide">\1</div>', body, flags=re.S)
    return re.sub(r"(<figure[^>]*>)(<svg.*?</svg>|<img[^>]*>)", r'\1<div class="picture">\2</div>', body, flags=re.S)


def search_entries(chapter, body: str) -> list[list[str]]:
    """What the search knows: [title, place, address, text], for each section and for each row of an appendix."""
    page, place = file_name(chapter.key), f"{label(chapter)}, {plain(chapter.title)}"
    entries, title, anchor = [], plain(chapter.title), ""
    pieces = re.split(r'<h([234]) id="([^"]+)">(.*?)</h\1>', body, flags=re.S)
    for n in range(0, len(pieces), 4):
        if n:
            anchor = pieces[n - 2]
            title = plain(re.sub(r'<span class="num">.*?</span>|<a class="here".*?</a>', "", pieces[n - 1]))
        text = pieces[n]
        rows = re.findall(r'<tr id="([^"]+)"><td[^>]*>(.*?)</td>(.*?)</tr>', text, flags=re.S)
        for row, first, rest in rows:
            name, cells = plain(first), [plain(cell) for cell in re.findall(r"<td[^>]*>(.*?)</td>", rest, flags=re.S)]
            if re.match(r"0x|[-−]?\d+$", name) and cells and cells[0]:  # people look for TON and not for 0x30
                name = f"{cells.pop(0)} ({name})"
            entries.append([name, f"{place}: {title}" if anchor else place, f"{page}#{row}", " · ".join(filter(None, cells))])
        if rows:
            text = re.sub(r"<tbody>.*?</tbody>", " ", text, flags=re.S)
        entries.append([title, place, f"{page}#{anchor}" if anchor else page, plain(text)])
    return entries


def menu(chapters, current=None) -> str:
    out, part = [], None
    for c in chapters:
        if c.part != part:
            if part is not None:
                out.append("</ul>")
            part = c.part
            out.append(f'<div class="part">{part.partition(": ")[2] or part}</div><ul>')
        here = ' aria-current="page"' if c is current else ""
        out.append(f'<li><a href="{file_name(c.key)}"{here}><span class="num">{c.label}</span>{c.title}</a></li>')
    return "".join(out) + "</ul>"


def frame(title: str, about: str, address: str, content: str, chapters, current=None, kind: str = "", head: str = "") -> str:
    return f'''<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(title)}</title><meta name="description" content="{html.escape(about)}">
<meta property="og:title" content="{html.escape(title)}"><meta property="og:description" content="{html.escape(about)}">
<link rel="canonical" href="{ADDRESS}{address}"><link rel="icon" href="data:,">{head}
<script>{THEME}</script><link rel="stylesheet" href="site.css"><script src="site.js" defer></script></head>
<body class="{kind}"><a class="skip" href="#content">Skip to the content</a>
<header class="bar">
<button class="open-menu" aria-expanded="false" aria-controls="menu">Menu</button>
<a class="name" href="index.html">LogicElements <span>Guide</span></a>
<button class="open-search">Search <kbd>/</kbd></button>
<nav aria-label="Tools"><a href="LogicElements-Guide.pdf">PDF</a><a href="{CODE}">GitHub</a><button class="theme">Dark</button></nav>
</header>
<nav id="menu" aria-label="Chapters">{menu(chapters, current)}</nav>
<main id="content">{content}</main>
<dialog class="search" aria-label="Search the guide"><input type="search" placeholder="Search the guide, such as TON or le compile" aria-label="Search the guide" autocomplete="off" spellcheck="false"><div class="count" role="status"></div><ol class="results"></ol></dialog>
</body></html>
'''


def chapter_page(chapters, n: int, body: str) -> str:
    c = chapters[n]
    sections = "".join(f'<li class="level-{level}"><a href="#{anchor.partition("--")[2]}">{shown}</a></li>'
                       for level, _, shown, anchor in c.headings if level <= 3)
    turn = []
    for step, word in ((-1, "Previous"), (1, "Next")):
        if 0 <= n + step < len(chapters):
            other = chapters[n + step]
            turn.append(f'<a class="{word.lower()}" href="{file_name(other.key)}" rel="{word[:4].lower()}"><small>{word}</small>{other.title}</a>')
    contents = f'<div class="title">On this page</div><ul>{sections}</ul>'
    content = (f'<article><header><div class="kicker">{label(c)}</div><h1>{c.title}</h1></header>'
               f'<details class="sections-short"><summary>On this page</summary><ul>{sections}</ul></details>{body}'
               f'<nav class="turn" aria-label="Next chapter">{"".join(turn)}</nav>'
               f'<p class="edit"><a href="{CODE}/issues/new">Report a mistake on this page</a></p></article>'
               f'<nav class="sections" aria-label="On this page">{contents}</nav>')
    first = re.search(r"<p>(.*?)</p>", body, re.S)
    about = plain(first.group(1)) if first else ABOUT
    return frame(f"{plain(c.title)} – LogicElements Guide", about[:200], file_name(c.key), content, chapters, c, "chapter")


def start_page(chapters) -> str:
    circuit = re.sub(r"<\?xml.*?\?>", "", (GUIDE.parent / "images" / "circuit-light.svg").read_text(encoding="utf-8"))
    circuit = circuit.replace("<svg", '<svg role="img" aria-label="Circuit of a pump that stops after an overload of two seconds"', 1)
    out, part = [], None
    for c in chapters:
        if c.part != part:
            if part is not None:
                out.append("</ol></section>")
            part = c.part
            name, _, about = part.partition(": ")
            out.append(f'<section><h2>{about or name}</h2><ol>')
        out.append(f'<li><a href="{file_name(c.key)}"><span class="num">{c.label}</span>{c.title}</a></li>')
    content = f'''<div class="sheet"><h1>The LogicElements Guide</h1><p class="about">{ABOUT}</p>
<div class="picture">{circuit}</div>
<table class="block"><tr><td><small>Circuit</small>Pump with overload stop</td><td><small>Program</small>8 instructions, 293 bytes</td><td><small>Explained in</small><a href="guided-tour.html">Chapter 3</a></td></tr></table></div>
<table class="ways"><tr><th><a href="guided-tour.html">Take the tour</a></th><td>Build the pump above, compile it, and watch it run.</td></tr>
<tr><th><a href="port-a-board.html">Port a board</a></th><td>Bring the runtime to your own hardware.</td></tr>
<tr><th><a href="elements.html">Look something up</a></th><td>Find an <a href="elements.html">element</a>, a <a href="commands.html">command</a>, or a <a href="instructions.html#status">status code</a>.<span class="keys"> To search everything, press <kbd>/</kbd>.</span></td></tr></table>
<div class="all">{"".join(out)}</ol></section></div>'''
    return frame("The LogicElements Guide", ABOUT, "", content, chapters, None, "start")


def write(chapters, folder: Path, pdf: Path, problem) -> None:
    names = [file_name(c.key) for c in chapters]
    if len(set(names)) != len(names) or "index.html" in names:
        problem("order.txt", "two chapters would have the same page")
    folder.mkdir(parents=True, exist_ok=True)
    for old in folder.iterdir():  # not the folder itself, which Windows keeps while a server or a window shows it
        if old.is_file():
            old.unlink()
    entries: list[list[str]] = []
    for n, c in enumerate(chapters):
        body = web_body(c, chapters)
        entries += search_entries(c, body)
        (folder / names[n]).write_text(chapter_page(chapters, n, body), encoding="utf-8", newline="\n")
    (folder / "index.html").write_text(start_page(chapters), encoding="utf-8", newline="\n")
    lost = '<article><header><h1>There is no such page</h1></header><p>The address may be old. Pick a chapter from the menu, or search with <kbd>/</kbd>.</p></article>'
    # GitHub shows this page at any wrong address, so it can't use relative links
    (folder / "404.html").write_text(frame("Page not found – LogicElements Guide", ABOUT, "404.html", lost, chapters, None, "chapter", f'<base href="{ADDRESS}">'),
                                     encoding="utf-8", newline="\n")
    index = json.dumps(entries, ensure_ascii=False, separators=(",", ":"))
    (folder / "search.js").write_text(f"window.searchIndex={index};\n", encoding="utf-8", newline="\n")
    for name in ("site.css", "site.js"):
        shutil.copyfile(HERE / name, folder / name)
    if pdf.exists():
        shutil.copyfile(pdf, folder / pdf.name)
    else:
        problem(pdf.name, "is missing, so the link to it goes nowhere")
    print(f"{folder}: {len(names) + 2} pages, {len(entries)} entries in the search")
