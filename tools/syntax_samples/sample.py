#!/usr/bin/env python3
"""Fetches pages and counts words."""

from __future__ import annotations

import asyncio
import re
from dataclasses import dataclass, field
from typing import Iterable, Optional

WORD = re.compile(r"\w+", re.UNICODE)
MAX_PAGES: int = 100


@dataclass
class Page:
    url: str
    status: int = 200
    words: list[str] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return 200 <= self.status < 300


class Crawler:
    """Crawls pages, at most `limit` at once."""

    def __init__(self, limit: int = 8, *, verbose=False):
        self.limit = limit
        self.verbose = verbose
        self._seen: set[str] = set()

    async def fetch(self, url: str) -> Optional[Page]:
        if url in self._seen or len(self._seen) >= MAX_PAGES:
            return None
        self._seen.add(url)
        await asyncio.sleep(0.01)
        text = f"page {url!r} has {len(url) * 2:>4} chars\n"
        return Page(url, words=WORD.findall(text))

    def summary(self, pages: Iterable[Page]) -> dict[str, int]:
        counts = {}
        for page in pages:
            if not page.ok:
                continue
            for word in page.words:
                counts[word] = counts.get(word, 0) + 1
        return dict(sorted(counts.items(), key=lambda kv: -kv[1]))


async def main(urls: list[str]) -> None:
    crawler = Crawler(limit=4, verbose=True)
    pages = await asyncio.gather(*(crawler.fetch(u) for u in urls))
    found = [p for p in pages if p is not None]
    print(f"{len(found)} pages", crawler.summary(found), sep=" | ")
    raw = rb"\x00\d+" + b'bytes'
    assert isinstance(raw, bytes), 'not bytes'


if __name__ == "__main__":
    asyncio.run(main(["https://example.com", 'https://example.org']))
