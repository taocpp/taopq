"""Check the rendered manual after a VitePress build. No network access."""

import re
import sys
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlsplit
from xml.etree import ElementTree

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "website/.vitepress/dist"
BASE = "/taopq/"
ORIGIN = "https://taocpp.github.io"


class Page(HTMLParser):
    def __init__(self, path):
        super().__init__()
        self.anchors = set()
        self.links = []
        self.canonicals = []
        self.noindex = False
        self.blocks = []
        self.in_block = False
        self.feed(path.read_text(encoding="utf-8"))
        self.close()

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if tag == "link" and values.get("rel") == "canonical":
            self.canonicals.append(values.get("href"))
        if tag == "meta" and values.get("name") == "robots" and "noindex" in values.get("content", ""):
            self.noindex = True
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
    sources[BASE + "dev/CONTRIBUTING.html"] = ROOT / "CONTRIBUTING.md"
    sources[BASE + "dev/Examples.html"] = ROOT / "example/README.md"
    files = {BASE + p.relative_to(DIST).as_posix(): p for p in DIST.rglob("*") if p.is_file()}
    pages = {url: Page(p) for url, p in files.items() if p.suffix == ".html"}
    expected = set(sources) | {BASE + "index.html", BASE + "404.html"}
    errors = []
    for path in sorted(expected - pages.keys()):
        errors.append(f"Missing page {path}")
    for path in sorted(pages.keys() - expected):
        errors.append(f"Unexpected page {path}")

    sitemap = ElementTree.parse(DIST / "sitemap.xml")
    locations = [loc.text or "" for loc in sitemap.findall("{*}url/{*}loc")]
    expected_urls = [ORIGIN + BASE] + [ORIGIN + path for path in sources]
    if sorted(locations) != sorted(expected_urls):
        errors.append("Sitemap must list the homepage and every manual chapter exactly once")

    links = blocks = 0
    for path, page in pages.items():
        is_error = path == BASE + "404.html"
        canonical = ORIGIN + (BASE if path == BASE + "index.html" else path)
        if page.canonicals != ([] if is_error else [canonical]):
            errors.append(f"{path}: unexpected canonical links {page.canonicals}")
        if page.noindex != is_error:
            errors.append(f"{path}: only the 404 page should have noindex")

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
            source = sources[path].relative_to(ROOT).as_posix()
            if "https://github.com/taocpp/taopq/blob/main/" + source not in page.links:
                errors.append(f"{path}: missing GitHub source link to {source}")
            markdown = sources[path].read_text(encoding="utf-8")
            examples = re.findall(r"^```[^\n]*\n(.*?)^```$", markdown, re.MULTILINE | re.DOTALL)
        elif path == BASE + "index.html":
            readme = (ROOT / "README.md").read_text(encoding="utf-8")
            marker = "<!-- source: doc/Installation.md -->"
            examples = re.findall(re.escape(marker) + r"\n```[^\n]*\n(.*?)^```$", readme, re.MULTILINE | re.DOTALL)[:1]
            if not examples:
                errors.append("Missing README first-query excerpt")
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
