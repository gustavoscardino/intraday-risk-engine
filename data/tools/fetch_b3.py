"""Download recent 15-minute B3 bars from Yahoo Finance into a separate folder.

Adapted from fetch_b3_yahoo.py at 39bd787. Yahoo timestamps mark the start of
each bar in UTC. The replay uses the closing time on the São Paulo clock.
"""

import argparse
import csv
import json
import sys
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone
from pathlib import Path

TICKERS = [
    ("PETR4", "Petrobras preferred", "Energy"),
    ("PRIO3", "PRIO common", "Energy"),
    ("VALE3", "Vale common", "Materials"),
    ("GGBR4", "Gerdau preferred", "Materials"),
    ("SUZB3", "Suzano common", "Materials"),
    ("ITUB4", "Itau Unibanco preferred", "Financials"),
    ("BBDC4", "Bradesco preferred", "Financials"),
    ("BBAS3", "Banco do Brasil common", "Financials"),
    ("B3SA3", "B3 common", "Financials"),
    ("ABEV3", "Ambev common", "Consumer"),
    ("RADL3", "Raia Drogasil common", "Consumer"),
    ("RENT3", "Localiza common", "Industrials"),
    ("WEGE3", "WEG common", "Industrials"),
    ("SBSP3", "Sabesp common", "Utilities"),
    ("EQTL3", "Equatorial common", "Utilities"),
]

BAR_MINUTES = 15


def fetch(symbol, period):
    url = (
        f"https://query1.finance.yahoo.com/v8/finance/chart/{symbol}.SA"
        f"?interval={BAR_MINUTES}m&range={period}&includePrePost=false"
    )
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
    for attempt in range(4):
        try:
            with urllib.request.urlopen(req, timeout=30) as resp:
                return json.loads(resp.read().decode("utf-8"))
        except (OSError, json.JSONDecodeError) as exc:
            if attempt == 3 or isinstance(exc, urllib.error.HTTPError) and exc.code == 404:
                sys.exit(f"Cannot download {symbol}: {exc}")
            time.sleep(2 * (attempt + 1))


def to_rows(symbol, payload):
    result = payload["chart"]["result"][0]
    offset = timedelta(seconds=result["meta"].get("gmtoffset", -10800))
    quote = result["indicators"]["quote"][0]
    now = datetime.now(timezone.utc)
    rows = []
    for i, ts in enumerate(result.get("timestamp") or []):
        o, h, l, c, v = (quote[k][i] for k in ("open", "high", "low", "close", "volume"))
        if c is None:  # Yahoo leaves gaps as nulls: keep them missing
            continue
        start_utc = datetime.fromtimestamp(ts, tz=timezone.utc)
        close_utc = start_utc + timedelta(minutes=BAR_MINUTES)
        if close_utc > now:  # bar still forming
            continue
        local = (close_utc + offset).replace(tzinfo=None)
        rows.append(
            (
                local.strftime("%Y-%m-%d %H:%M:%S"),
                symbol,
                o if o is not None else c,
                h if h is not None else c,
                l if l is not None else c,
                c,
                int(v or 0),
            )
        )
    # Yahoo appends the closing-auction print as a flat zero-volume point after the last regular
    # bar (e.g. a "17:15" bar on the day of the download): drop such trailing points per day.
    by_day = {}
    for r in rows:
        by_day.setdefault(r[0][:10], []).append(r)
    out = []
    for day in sorted(by_day):
        rs = by_day[day]
        while rs and rs[-1][6] == 0 and rs[-1][2] == rs[-1][3] == rs[-1][4] == rs[-1][5]:
            rs.pop()
        out.extend(rs)
    return out


def download(period):
    today = datetime.now(timezone(timedelta(hours=-3))).date().isoformat()
    rows = []
    with ThreadPoolExecutor(max_workers=5) as pool:
        requests = [(symbol, pool.submit(fetch, symbol, period)) for symbol, _, _ in TICKERS]
        for symbol, request in requests:
            payload = request.result()
            # Skip the entire current session, even if some bars have closed.
            bars = [row for row in to_rows(symbol, payload) if row[0][:10] < today]
            if not bars:
                sys.exit(f"No completed sessions for {symbol}. No files written.")
            rows.extend(bars)
    return sorted(rows, key=lambda row: (row[0], row[1]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--out", type=Path, default=Path(__file__).resolve().parents[2] / "build/downloaded/b3_real"
    )
    parser.add_argument("--range", default="60d", help="Yahoo Finance lookback period")
    parser.add_argument("--replace", action="store_true", help="replace local history with the download")
    args = parser.parse_args()
    if args.out.resolve() == Path(__file__).resolve().parents[1] / "b3_real":
        parser.error("Choose an output directory separate from the versioned B3 snapshot.")

    prices = args.out / "prices_15m.csv"
    assets = args.out / "assets.csv"
    existing = []
    if prices.exists() and not args.replace:
        with prices.open(newline="", encoding="utf-8") as source:
            reader = csv.reader(source)
            next(reader)
            existing = list(reader)

    # Preserve previously downloaded sessions, including any missing bars.
    last_day = max((row[0][:10] for row in existing), default="")
    added = [row for row in download(args.range) if row[0][:10] > last_day]
    args.out.mkdir(parents=True, exist_ok=True)
    if added:
        with prices.open("w", newline="", encoding="utf-8") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(["timestamp", "ticker", "open", "high", "low", "close", "volume"])
            writer.writerows(existing)
            for stamp, symbol, o, h, low, close, volume in added:
                writer.writerow(
                    [stamp, symbol, f"{o:.4f}", f"{h:.4f}", f"{low:.4f}", f"{close:.4f}", volume]
                )

    if not existing or not assets.exists():
        with assets.open("w", newline="", encoding="utf-8") as output:
            writer = csv.writer(output, lineterminator="\n")
            writer.writerow(["ticker", "name", "sector", "market_beta"])
            writer.writerows((*ticker, "") for ticker in TICKERS)
    print(f"Kept {len(existing)} bars and added {len(added)} in {prices}")


if __name__ == "__main__":
    main()
