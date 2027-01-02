"""Check the Markdown conventions used by the taoPQ manual. No network access."""

import re
import sys
from pathlib import Path
from textwrap import dedent
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[1]
DOC = ROOT / "doc"
TOC = DOC / "TOC.md"
API = DOC / "API.md"
CODE_WIDTH = 80


def slug(title):
    # The manual uses simple ATX headings, sometimes containing links or inline code.
    title = re.sub(r"\[([^]]+)\]\([^)]+\)", r"\1", title).lower()
    return "".join(c for c in title if c.isalnum() or c in "-_ ").replace(" ", "-")


def contains_excerpt(source, excerpt):
    lines = source.splitlines()
    size = len(excerpt)
    return any(
        dedent("\n".join(lines[i:i + size])) == dedent("\n".join(excerpt))
        for i, line in enumerate(lines) if line.lstrip() == excerpt[0].lstrip()
    )


def check_sqlstate(errors):
    # The SQLSTATE test uses a ZZZ suffix to exercise each class fallback.
    tests = (ROOT / "test/unit/sqlstate.cpp").read_text(encoding="utf-8")
    index = (DOC / "SQLSTATE.md").read_text(encoding="utf-8")
    expected = set()
    for types, code in re.findall(r'check_state< (.+?) >\( "([A-Z0-9]{5})" \);', tests):
        if types != "sql_error":
            key = code[:2] if code.endswith("ZZZ") else code
            expected.add((key, types.split(",")[0]))
    rows = re.findall(r"^\| `([A-Z0-9]+)` \| `([^`]+)` \|$", index, re.MULTILINE)
    for code, name in sorted(expected.symmetric_difference(rows)):
        errors.append(f"SQLSTATE.md: check {code} {name} against test/unit/sqlstate.cpp")
    if not expected or len(rows) != len(set(rows)):
        errors.append("SQLSTATE.md: missing test cases or duplicate entries")


def check():
    pages = [ROOT / name for name in ("README.md", "CONTRIBUTING.md", "AGENTS.md", "website/README.md", "example/README.md")]
    for directory in (DOC, ROOT / "agents", ROOT / "maintenance"):
        pages.extend(sorted(directory.glob("*.md")))
    anchors = {page: set() for page in pages}
    links = []
    chapters = set()
    errors = []
    excerpts = 0

    for page in pages:
        source = None
        fence = None
        for number, line in enumerate(page.read_text(encoding="utf-8").splitlines(), 1):
            where = f"{page.relative_to(ROOT)}:{number}"
            if fence:
                if line.strip() != "```":
                    if not literal_output and (width := len(line.expandtabs())) > CODE_WIDTH:
                        errors.append(f"{where}: code line is {width} columns (maximum {CODE_WIDTH})")
                    code.append(line)
                    continue
                if source:
                    if not source.is_file() or not code:
                        errors.append(f"{fence}: missing source or empty excerpt")
                    else:
                        text = source.read_text(encoding="utf-8")
                        if not contains_excerpt(text, code):
                            errors.append(f"{fence}: excerpt differs from {source.relative_to(ROOT)}")
                        excerpts += 1
                source = fence = None
                continue
            if source and line.strip() not in ("```cpp", "```c++"):
                errors.append(f"{where}: expected a C++ fence after source marker")
                source = None
            if line.lstrip().startswith("```"):
                fence = where
                literal_output = line.lstrip()[3:].strip() == "text"
                code = []
                continue
            if line.startswith("<!-- source:"):
                marker = re.fullmatch(r"<!-- source: ((?:example|integration|test)/[\w/.-]+|doc/(?:Installation|Coroutines)\.md) -->", line)
                if marker and ".." not in marker[1]:
                    source = ROOT / marker[1]
                else:
                    errors.append(f"{where}: invalid source marker")
                continue
            if heading := re.match(r"^#+ (.+)$", line):
                name = slug(heading[1])
                if name in anchors[page]:
                    errors.append(f"{where}: duplicate heading #{name}")
                anchors[page].add(name)
            anchors[page].update(re.findall(r'<a (?:id|name)="([^"]+)">', line))
            prose = re.sub(r"`[^`]*`", "", line)
            for href in re.findall(r"\]\(([^\s)]+)\)", prose):
                if re.match(r"^[a-zA-Z]+:", href):
                    continue
                path, _, fragment = unquote(href).partition("#")
                target = (page.parent / path).resolve() if path else page
                links.append((where, href, target, fragment))
                if page == TOC:
                    chapters.add(target)
        if fence or source:
            errors.append(f"{page.name}: incomplete fence or source marker")

    for where, href, target, fragment in links:
        if not target.exists() or (fragment and target in anchors and fragment not in anchors[target]):
            errors.append(f"{where}: broken link {href}")
    for chapter in DOC.glob("*.md"):
        if chapter != TOC and chapter not in chapters:
            errors.append(f"TOC.md: missing {chapter.name}")
    index = API.read_text(encoding="utf-8")
    for header in sorted((ROOT / "include/tao/pq").glob("*.hpp")):
        if f"`{header.name}`" not in index:
            errors.append(f"API.md: missing {header.name}")
    check_sqlstate(errors)
    if not excerpts:
        errors.append("No source excerpts found")
    for error in errors:
        print(error, file=sys.stderr)
    print(f"Checked {len(pages)} pages, {len(links)} local links and {excerpts} source excerpts")
    return int(bool(errors))


if __name__ == "__main__":
    sys.exit(check())
