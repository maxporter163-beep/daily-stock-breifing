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
the newspaper page (step 4b) and the session's final message, not the
repository.

## Step 4b: Update the newspaper page

The reader wants the briefing as the newspaper-style "Daily stock
briefing" page at https://claude.ai/artifact/QkTCWHrDCvTUQiiKgdhNmn.
Update that same artifact every run. Never create a new one.

1. Read it with the Artifact tool (`action: "read"`). Then Read every line
   of the saved HTML file it names, and copy that file into your
   scratchpad.
2. Keep all of the CSS, HTML and script logic exactly as they are, and
   replace only two lines:
   - **`const H={...};`**: three months of daily closes, as
     `{"SYMBOL":[["YYYY-MM-DD",close],...]}`. Cover every watchlist symbol
     plus `^NZ50 ^GSPC ^IXIC NZDUSD=X GC=F SI=F`. Fetch each one with
     curl from
     `https://query1.finance.yahoo.com/v8/finance/chart/<SYMBOL>?range=3mo&interval=1d`,
     URL-encoding `^` and `=`. Date each close by the exchange's local
     date (timestamp + `meta.gmtoffset`), skip null or zero closes, and
     keep one row per date (the last one). If a row clearly conflicts with
     a reported close, use the reported close.
   - **`const B={...};`**: today's content, in the same schema as the
     existing page:
     - `meta`, `figs`, `board`;
     - three `stories`, each with a chart symbol;
     - `market` multiples and notes;
     - `upside` rows with `stale` flags;
     - one `stocks` entry per watchlist stock, with price, day %, 52-week
       range, news, analysts, watch and takeaway;
     - five `discovery` entries and the `footer`.

     Use the briefing's NZ date and the same prices as the Live prices
     table. Write it in the page's plain newspaper voice, with inline
     source links, and invent nothing.
3. Publish the edited file to that URL with `url` set.
4. Put the link on the first line of the final message and in the push
   notification.

If publishing fails, still deliver the briefing in the final message, and
say that the page could not be updated.

## Step 5: Notify

Send a push notification to the Claude mobile app with the
`PushNotification` tool. Keep it short:

- First line: `Stock briefing ready - <NZ date>`
- Then the single most important development, in under 150 characters.

If the build failed, the notification should say
`Stock briefing FAILED - <short reason>`.

If the `PushNotification` tool is not available in this session, do not
use any other notification service. Say so at the top of your final
message.

## Step 6: Final message

End the session by printing the complete briefing as your final message,
so it can be read directly in the Claude app. After it, add a short "Run
notes" list:

- quote coverage (from the pack header);
- roughly how many searches and page fetches you ran;
- any stock where recent information could not be found;
- whether the push notification was sent.
