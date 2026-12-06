"""Checks every relative link (and #anchor) in the repository's markdown files. Exit code 1 if any is broken.
   python tests/check-docs-links.py
"""
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
SKIP = {".git", "node_modules", "data", ".logs", "fixtures"}
LINK = re.compile(r"\]\(([^)\s]+)\)")


def slug(heading: str) -> str:
    """GitHub-style anchor of a heading."""
    h = re.sub(r"`", "", heading.strip().lower())
    h = re.sub(r"[^\w\- ]", "", h, flags=re.UNICODE)
    return h.replace(" ", "-")


def anchors(path: str) -> set:
    out = set()
    in_code = False
    for line in open(path, encoding="utf-8"):
        if line.startswith("```"):
            in_code = not in_code
        m = re.match(r"^#{1,6}\s+(.*)$", line)
        if m and not in_code:
            out.add(slug(m.group(1)))
    return out


bad, n = [], 0
for base, dirs, files in os.walk(ROOT):
    dirs[:] = [d for d in dirs if d not in SKIP]
    for f in files:
        if not f.endswith(".md"):
            continue
        path = os.path.join(base, f)
        in_code = False
        for ln, line in enumerate(open(path, encoding="utf-8"), 1):
            if line.startswith("```"):
                in_code = not in_code
            if in_code:
                continue
            for m in LINK.finditer(line):
                target = m.group(1)
                if re.match(r"^[a-z]+:", target, re.I):
                    continue
                n += 1
                file_part, _, frag = target.partition("#")
                dest = os.path.normpath(os.path.join(os.path.dirname(path), file_part)) if file_part else path
                rel = os.path.relpath(path, ROOT)
                if not os.path.exists(dest):
                    bad.append(f"{rel}:{ln}: missing file  {target}")
                elif frag and dest.endswith(".md") and frag not in anchors(dest):
                    bad.append(f"{rel}:{ln}: missing anchor {target}")
print(f"checked {n} links")
for b in bad:
    print("BROKEN", b)
sys.exit(1 if bad else 0)
