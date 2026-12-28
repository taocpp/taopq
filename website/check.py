"""Check the rendered manual after a VitePress build. No network access."""

import re
import sys
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "website/.vitepress/dist"
BASE = "/taopq/"


class Page(HTMLParser):
    def __init__(self, path):
        super().__init__()
        self.anchors = set()
        self.links = []
        self.blocks = []
        self.in_block = False
        self.feed(path.read_text(encoding="utf-8"))
        self.close()

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if "id" in values:
            self.anchors.add(values["id"])
        if tag == "a" and "name" in values:
            self.anchors.add(values["name"])
        if tag in ("a", "link") and "href" in values:
            self.links.append(values["href"])
        if tag in ("script", "img") and "src" in values:
            self.links.append(values["src"])
        if tag == "pre":
            self.in_block = True
            self.blocks.append("")

    def handle_data(self, data):
        if self.in_block:
            self.blocks[-1] += data

    def handle_endtag(self, tag):
        if tag == "pre":
            self.in_block = False


def check():
    sources = {BASE + "dev/" + p.stem + ".html": p for p in (ROOT / "doc").glob("*.md")}
    files = {BASE + p.relative_to(DIST).as_posix(): p for p in DIST.rglob("*") if p.is_file()}
    pages = {url: Page(p) for url, p in files.items() if p.suffix == ".html"}
    expected = set(sources) | {BASE + "index.html", BASE + "404.html"}
    errors = []
    for path in sorted(expected - pages.keys()):
        errors.append(f"Missing page {path}")
    for path in sorted(pages.keys() - expected):
        errors.append(f"Unexpected page {path}")

    links = blocks = 0
    for path, page in pages.items():
        for href in page.links:
            target = urlsplit(urljoin(path, href))
            if target.scheme or target.netloc:
                continue
            links += 1
            url = unquote(target.path)
            if url.endswith("/"):
                url += "index.html"
            if url not in files or (url in pages and target.fragment
                                    and unquote(target.fragment) not in pages[url].anchors):
                errors.append(f"{path}: broken link {href}")

        if path in sources:
            markdown = sources[path].read_text(encoding="utf-8")
            examples = re.findall(r"^```[^\n]*\n(.*?)^```$", markdown, re.MULTILINE | re.DOTALL)
        elif path == BASE + "index.html":
            readme = (ROOT / "README.md").read_text(encoding="utf-8")
            marker = "<!-- source: example/tutorial/main.cpp -->"
            examples = re.findall(re.escape(marker) + r"\n```[^\n]*\n(.*?)^```$", readme, re.MULTILINE | re.DOTALL)[:1]
            if not examples:
                errors.append("Missing README tutorial excerpt")
        else:
            continue
        if len(page.blocks) != len(examples):
            errors.append(f"{path}: expected {len(examples)} code blocks, found {len(page.blocks)}")
        for number, (source, rendered) in enumerate(zip(examples, page.blocks), 1):
            blocks += 1
            if source.rstrip("\n") != rendered.rstrip("\n"):
                errors.append(f"{path}: rendered code block {number} differs from source")

    for message in errors:
        print(message, file=sys.stderr)
    print(f"Checked {len(pages)} HTML files, {links} local links and {blocks} code blocks")
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(check())
