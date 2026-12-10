#!/usr/bin/env python3
"""Build the visual daily briefing page.

Usage:
    python3 scripts/build_page.py output/briefing.json output/briefing.html

Reads the briefing content (see examples/briefing.example.json for the
format), fetches three months of daily closes from Yahoo Finance for every
symbol the page charts, and writes a self-contained HTML page from
templates/briefing.html.

NZX symbols (".NZ" and "^NZ50") get today's live price from the JSON
(stock "price", or "overrides") as their last point, so charts match the
prices quoted in the text.
"""
import datetime
import json
import os
import subprocess
import sys
from zoneinfo import ZoneInfo

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMPLATE = os.path.join(ROOT, "templates", "briefing.html")


def tz_for(sym):
    if sym.endswith(".NZ") or sym == "^NZ50":
        return "Pacific/Auckland"
    if sym.endswith(".AX") or sym == "^AXJO":
        return "Australia/Sydney"
    if sym.endswith("=X"):
        return "Europe/London"
    return "America/New_York"


def fetch(sym):
    url = ("https://query1.finance.yahoo.com/v8/finance/chart/"
           + sym.replace("^", "%5E").replace("=", "%3D")
           + "?range=3mo&interval=1d")
    try:
        raw = subprocess.run(["curl", "-s", "--max-time", "20", "-A", "Mozilla/5.0", url],
                             capture_output=True, text=True, check=False).stdout
        res = json.loads(raw)["chart"]["result"][0]
        closes = res["indicators"]["quote"][0]["close"]
        tz = ZoneInfo(tz_for(sym))
        out = {}
        for t, v in zip(res["timestamp"], closes):
            if v:
                out[datetime.datetime.fromtimestamp(t, tz).strftime("%Y-%m-%d")] = round(v, 4)
        return out
    except Exception as exc:  # keep building; the page shows "not available"
        print(f"warning: no history for {sym}: {exc}", file=sys.stderr)
        return {}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, encoding="utf-8") as f:
        b = json.load(f)

    syms = []
    for s in b["stocks"]:
        syms.append(s["symbol"])
    for s in b["stories"]:
        syms.append(s["symbol"])
    for m in b["market"]["multiples"]:
        syms.append(m["symbol"])
    syms = list(dict.fromkeys(syms))

    today = b["meta"]["date_iso"]
    live = {s["symbol"]: s["price"] for s in b["stocks"] if s.get("price") is not None}
    live.update(b.get("overrides", {}))

    hist = {}
    for sym in syms:
        d = fetch(sym)
        if d and sym in live and (sym.endswith(".NZ") or sym == "^NZ50"):
            d[today] = live[sym]
        hist[sym] = [[k, v] for k, v in sorted(d.items())]
        print(f"{sym}: {len(hist[sym])} points", file=sys.stderr)

    def js(obj):
        return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")

    with open(TEMPLATE, encoding="utf-8") as f:
        page = f.read()
    page = page.replace("/*BRIEFING_DATA*/null", js(b)).replace("/*HISTORY_DATA*/{}", js(hist))
    with open(dst, "w", encoding="utf-8") as f:
        f.write(page)
    print(f"wrote {dst}", file=sys.stderr)


if __name__ == "__main__":
    main()
