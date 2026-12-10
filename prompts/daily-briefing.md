# Daily stock briefing: instructions for Claude Code

You are running unattended, usually as a Claude Code cloud scheduled task
at 10:05 Pacific/Auckland, just after the NZX opens at 10:00. Nobody is watching, so do not ask questions:
make sensible decisions, note them in the briefing, and finish the whole
procedure. The reader will read your final message on a phone.

## Step 1: Build the C program

From the repository root:

```bash
make check-deps || bash scripts/cloud-setup.sh
make
make test
```

If the build still fails, skip to step 6 and report the error in the
notification and final message instead of writing a briefing.

## Step 2: Run it and read its output

```bash
mkdir -p output
./stock-briefing --output output/research-input.md
```

Read `output/research-input.md` in full. It contains:

1. **Market snapshot**: indices, NZD/USD and commodities.
2. **Watchlist snapshot**: delayed prices, day and 1-month moves and the
   52-week range for every tracked stock. The watchlist is
   `config/stocks.txt`, so do not add or drop stocks.
3. **Data quality notes**: any symbol marked STALE, UNAVAILABLE or SKIPPED
   needs its price found by web search.
4. **Research brief**: the content, rules and format of the briefing.
   Follow it exactly.

If every quote is UNAVAILABLE, the cloud environment is probably blocking
`query1.finance.yahoo.com`. Carry on, find prices by web search, and give
each price's date.

## Step 3: Research thoroughly

This is the most important step. Do not cut it short. A thin briefing is
a failed run. Use WebSearch, and use WebFetch to open the most useful
results; search snippets alone are not enough. Run independent searches in
parallel.

Hard minimums: about 30 searches in total, and at least one WebFetch of a
source article or announcement for every watchlist stock and for each
discovery candidate (so 15 or more fetches). If a page will not load, fetch
another source for that stock.

Minimum coverage:

- **Market** (at least 3 searches): the latest NZX 50 close and drivers;
  the latest US session (S&P 500, Nasdaq); RBNZ/OCR and NZ macro news;
  plus commodities or FX if they moved notably in the snapshot.
- **Every watchlist stock** (at least 2 searches each):
  1. latest company news and announcements (NZX/ASX announcements,
     results, guidance, deals);
  2. analyst view: Buy/Hold/Sell counts, consensus rating and target,
     recent upgrades/downgrades and target changes with firm and date.
     Try MarketScreener, the company's investor page, broker commentary
     reported by the NZ Herald/BusinessDesk/NBR/Reuters, and FNArena or
     Simply Wall St for ASX/NZX consensus.
  For ETFs (IVW, NPF, ETPMAG.AX), search for the drivers of the
  underlying assets instead of analyst ratings.
- **Stock discovery** (at least 4 searches): NZX broker upgrades, NZX
  stocks with strong recent momentum or new contracts, recent capital
  raisings or IPOs, and notable ASX/US names with NZ relevance. Then
  research each of the five chosen stocks at least once.
- **Upcoming catalysts**: check for results dates, AGMs, dividend dates and
  regulatory decisions in the next four weeks.

Prefer primary and reputable sources: NZX announcements, company releases,
the RBNZ, Reuters, the NZ Herald, BusinessDesk, NBR, Bloomberg and
MarketScreener. Every figure needs a date. If the newest figure you can
find is more than two weeks old, say how old it is.

Never invent analyst ratings, counts or price targets. If you cannot find
them after searching, write "not found" rather than guessing.

Before writing, check that every watchlist stock has at least one source
dated within the last 30 days, or an explicit note that nothing recent was
found. Search again for any stock that falls short.

## Step 3b: Refresh to live NZX opening prices

The reader wants today's live NZX prices, not yesterday's close. The run
starts at 10:05, so the first pack usually still shows the previous close
(Yahoo's NZX data is delayed by about 20 minutes). After the research in
step 3, just before writing, run the program again:

```bash
./stock-briefing --output output/research-input-open.md
```

For each watchlist stock:

1. If the new pack's "Price time (NZ)" is today's NZ date, use that price.
2. Otherwise, search the web for "<company name> NZX share price" (or the
   ASX/Nasdaq equivalent). Use a figure only if the result clearly shows
   today's date and a time; give that time and the source.
3. If neither works, write "opening price not yet available" and use the
   previous close, marked as such.

Never present an undated or previous-day price as live. Use the refreshed
prices as the "Last price" for every upside/downside calculation, and say
which price was used.

## Step 4: Write the briefing

Follow the format in the research brief. Write it in Markdown, with inline
source links, and save it to `output/briefing.md` in the session.

Straight after the date line, add a **Live prices** table: every
watchlist stock with its price, % change from the previous close, the
price time (NZ), and the source (Yahoo pack or a linked web result). Then
continue with the three most important developments.

The briefing's date is the NZ date on the "Generated:" line at the top of
the research pack. Never use the next or previous day, whatever time the
run happens.

Do not commit or push anything to git. The briefing is delivered through
the session's final message and the visual page (step 4b), not the
repository.

## Step 4b: Build and publish the visual briefing page

The reader's main view is a newspaper-style page with colour and charts,
built from `templates/briefing.html`. You do not write HTML: you write the
content as JSON and a script builds the page.

1. Write `output/briefing.json` with the same facts as `output/briefing.md`.
   Copy the structure of `examples/briefing.example.json` exactly: same keys,
   same field types. Notes on the fields:
   - `meta.date_iso` is the briefing's NZ date (YYYY-MM-DD). `meta.tab` is
     "Markets · <Weekday> <D Month YYYY>". `meta.headline` states the day's
     main finding in one sentence of about 12–18 words, like a newspaper
     headline. `meta.dek` gives two or three plain sentences of context.
     `meta.price_note` says when the prices were taken and their source.
   - `overrides` holds `{"^NZ50": <NZX 50 price used today>}`.
   - `figs`: six or seven key figures (NZX 50, S&P 500, Nasdaq, NZD/USD,
     OCR, plus whatever moved most). `dir` is -1 for a fall, 1 for a rise
     and 0 for flat.
   - `board.heading` and every other `heading` state that section's
     finding, checked against the data. Don't use generic titles.
   - `stories`: exactly the three top developments. `symbol` is the Yahoo
     symbol whose three-month chart best illustrates the story. `fmt` is the
     number of decimals on its axis. `mark` is an optional
     `{"date","label"}` that marks the day of the event.
   - `market.multiples`: keep the six symbols from the example unless one
     is irrelevant. `market.notes` holds three to five short HTML bullets.
   - `upside.rows`: one row per stock with a consensus or broker target,
     using the same % upside and price as the briefing. `stale` is true when
     the target is undated or more than four weeks old. Leave ETFs out.
   - `stocks`: every watchlist stock, in watchlist order. `symbol` is the
     Yahoo symbol to chart. If a stock's own price is unavailable, chart a
     proxy and explain it in `proxy_note`. `price` and `day_pct` are the live
     values from step 3b; `low52`/`high52` come from the pack. `news`,
     `analysts`, `watch` and `takeaway` are short HTML strings, with
     `<a href>` source links in `news` and `analysts`. Each stays under
     about 60 words.
   - `discovery`: the five research candidates. `footer`: the run's
     caveats in plain sentences.
   Only `stories[].html`, `market.notes`, and the stock `news`, `analysts`,
   `watch` and `takeaway` fields may contain HTML (`<b>`, `<a href>`). Every
   other field is plain text.
2. Build and check the page:

   ```bash
   python3 scripts/build_page.py output/briefing.json output/briefing.html
   node scripts/check_page.js output/briefing.html
   ```

   The check must print `errors=none overflow=none` at both widths. If it
   doesn't, fix the JSON (usually an over-long word or a bad value) and
   rebuild. Fix it once; don't loop.
3. Publish the page with the `Artifact` tool to the existing briefing
   page, so the link stays the same every day:
   `https://claude.ai/artifact/QkTCWHrDCvTUQiiKgdhNmn`.
   First call `Artifact` with `action: "read"` and that `url`, then publish
   with `file_path: output/briefing.html` and the same `url`. If that
   publish is refused, or the `Artifact` tool is not available, publish
   `output/briefing.html` as a new artifact and give that link instead.
   Note the problem in the run notes.

## Step 5: Notify

Send a push notification to the Claude mobile app with the
`PushNotification` tool. Keep it short:

- First line: `Stock briefing ready - <NZ date>`
- Then the single most important development, in under 150 characters.
- End with the briefing page link.

If the build failed, the notification should say
`Stock briefing FAILED - <short reason>`.

If the `PushNotification` tool is not available in this session, do not
use any other notification service. Say so at the top of your final
message.

## Step 6: Final message

End the session with a final message. Start it with the link to the visual
briefing page on its own line, then print the complete markdown briefing
so it can also be read directly in the Claude app. After it, add a short
"Run notes" list:

- quote coverage (from the pack header);
- roughly how many searches and page fetches you ran;
- any stock where recent information could not be found;
- whether the push notification was sent;
- whether the visual page was built, checked and published to the usual
  link.
