"""Refreshes assets/catalog/workshop.tsv from each map's public page.

bakkesplugins.com/maps/<id> redirects to the map's page on modifyapp.com. This
script reads the title, author, description, downloads, rating, file size and
last update from that page and rewrites the catalog. Map IDs and thumbnails are
kept as they are. A map whose page cannot be read keeps its current row.

Run from the repository folder (Windows 10 1803+ for curl.exe):

    python tools\\workshop-catalog\\refresh_workshop_catalog.py

Columns (tab separated, one map per line):
    id, name, author, description, thumbnail, downloads, rating, rating count,
    size in MB, last updated (YYYY-MM-DD)
The app reads the first four columns from older catalogs too.
"""

from __future__ import annotations

import argparse
import html
import os
import re
import subprocess
import sys
import time
from pathlib import Path

USER_AGENT = (
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36"
)
JUNK_DESCRIPTIONS = {"", "no description provided."}
MAX_DESCRIPTION = 600


def fetch(map_id: str) -> str | None:
    curl = Path(os.environ.get("SystemRoot", r"C:\Windows")) / "System32" / "curl.exe"
    command = [str(curl) if curl.is_file() else "curl", "-4", "-fsSL", "--compressed",
               "--connect-timeout", "10", "--max-time", "60", "--retry", "2",
               "-A", USER_AGENT, f"https://bakkesplugins.com/maps/{map_id}"]
    result = subprocess.run(command, capture_output=True, timeout=150)
    if result.returncode != 0 or not result.stdout:
        return None
    return result.stdout.decode("utf-8", errors="replace")


def meta(page: str, prop: str) -> str:
    match = re.search(r'<meta property="' + re.escape(prop) + r'" content="([^"]*)"', page)
    return clean(html.unescape(match.group(1))) if match else ""


def clean(text: str) -> str:
    return re.sub(r"\s+", " ", text.replace("\t", " ")).strip()


def number(page: str, key: str) -> float | None:
    # The page data is escaped JSON: \"key\",value. Values that are not plain
    # numbers (references, missing values) are ignored.
    match = re.search(r'\\"' + key + r'\\",(-?\d+(?:\.\d+)?)(?=[,\]}])', page)
    return float(match.group(1)) if match else None


def date(page: str, key: str) -> str:
    match = re.search(r'\\"' + key + r'\\",\\"(\d{4}-\d{2}-\d{2})T', page)
    return match.group(1) if match else ""


def parse(page: str) -> dict[str, str] | None:
    name = meta(page, "og:title")
    if not name or "just a moment" in name.lower():
        return None
    author = ""
    alt = meta(page, "og:image:alt")
    by = re.search(r" · by (.+)$", alt)
    if by:
        author = by.group(1).strip()
    description = meta(page, "og:description")
    if len(description) > MAX_DESCRIPTION:
        description = description[:MAX_DESCRIPTION].rsplit(" ", 1)[0] + "..."
    size = re.search(r'\\"fileName\\",\\"[^\\]+\\",\\"sizeBytes\\",(\d+)', page)
    downloads = number(page, "downloadCount")
    rating = number(page, "ratingAverage")
    rating_count = number(page, "ratingCount")
    return {
        "name": name,
        "author": author,
        "description": description,
        "downloads": str(int(downloads)) if downloads is not None else "",
        "rating": f"{rating:.1f}" if rating is not None and rating_count else "",
        "ratingCount": str(int(rating_count)) if rating_count else "",
        "sizeMb": f"{int(size.group(1)) / (1024 * 1024):.1f}" if size else "",
        "updated": date(page, "updatedAt") or date(page, "publishedAt"),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--catalog", default="assets/catalog/workshop.tsv")
    parser.add_argument("--delay", type=float, default=0.6, help="seconds between pages")
    args = parser.parse_args()

    catalog = Path(args.catalog)
    rows = [line.rstrip("\r\n").split("\t") for line in
            catalog.read_text(encoding="utf-8-sig").splitlines() if line.strip()]
    out: list[str] = []
    failed: list[str] = []
    for index, row in enumerate(rows, 1):
        row += [""] * (10 - len(row))
        map_id = row[0]
        page = fetch(map_id) if map_id.isdigit() else None
        fresh = parse(page) if page else None
        if fresh is None:
            failed.append(map_id)
        else:
            row[1] = fresh["name"] or row[1]
            row[2] = fresh["author"] or row[2]
            if fresh["description"]:
                row[3] = fresh["description"]
            elif row[3].strip().lower() in JUNK_DESCRIPTIONS:
                row[3] = ""
            row[5:10] = [fresh["downloads"], fresh["rating"], fresh["ratingCount"],
                         fresh["sizeMb"], fresh["updated"]]
        out.append("\t".join(clean(field) for field in row[:10]))
        print(f"[{index}/{len(rows)}] {map_id}: {'kept' if fresh is None else row[1]}", flush=True)
        time.sleep(args.delay)

    raw = catalog.read_bytes()
    newline = "\r\n" if b"\r\n" in raw else "\n"
    with catalog.open("w", encoding="utf-8-sig" if raw.startswith(b"\xef\xbb\xbf") else "utf-8",
                      newline="") as handle:
        handle.write(newline.join(out) + newline)
    print(f"Updated {len(rows) - len(failed)} of {len(rows)} maps.")
    if failed:
        print("Could not read (kept as they were): " + ", ".join(failed))
    return 0


if __name__ == "__main__":
    sys.exit(main())
