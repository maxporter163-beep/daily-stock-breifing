/*
 * main.c - Daily stock briefing: data-gathering stage.
 *
 * This program no longer calls any AI API or SMS service. It:
 *   1. reads the watchlist (config/stocks.txt) and market list
 *      (config/market.txt),
 *   2. fetches a delayed price snapshot for every symbol,
 *   3. prints a Markdown "research input pack" for Claude Code, which
 *      does the research and writes the final briefing.
 *
 * It also has a "newspaper" mode (--newspaper FILE). This takes the
 * briefing Claude wrote, files it as today's dated edition, and renders
 * a newspaper-style HTML front page. The page shows today's 10:05
 * edition with yesterday's edition below it. Each day's Markdown and
 * page are kept in editions/ and committed, so the archive builds up.
 *
 * Progress messages go to stderr so stdout contains only the pack.
 *
 * Exit codes: 0 = pack written (even if some quotes failed),
 *             1 = fatal error (no watchlist, bad arguments, write failure).
 */
#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <curl/curl.h>

#include "quotes.h"
#include "report.h"
#include "watchlist.h"

#define DEFAULT_STOCKS "config/stocks.txt"
#define DEFAULT_MARKET "config/market.txt"
#define DEFAULT_EDITIONS "editions"
#define DEFAULT_HTML "output/newspaper.html"
#define DEFAULT_EDITION_TIME "10:05"

/* Pause between requests so we do not hammer the data provider. */
#define REQUEST_GAP_MS 250

typedef struct {
    const char *stocks_path;
    const char *market_path;
    const char *output_path; /* NULL = stdout only */
    int offline;
    /* Newspaper mode */
    const char *newspaper_path; /* briefing Markdown; NULL = pack mode */
    const char *editions_dir;   /* archive of dated editions */
    const char *html_path;      /* rendered front page */
    const char *edition_time;   /* label for the edition, e.g. "10:05" */
    const char *date_override;  /* YYYY-MM-DD, NULL = today in NZ */
} Options;

static void usage(FILE *out) {
    fprintf(out,
        "Usage: stock-briefing [options]\n\n"
        "Gathers market data for the watchlist and prints a research input\n"
        "pack (Markdown) for Claude Code to turn into the daily briefing.\n\n"
        "Options:\n"
        "  --stocks FILE   watchlist file (default %s)\n"
        "  --market FILE   market indices/FX file (default %s)\n"
        "  --output FILE   also write the pack to FILE\n"
        "  --offline       do not fetch prices (for testing)\n"
        "  --help          show this help\n\n"
        "Newspaper mode (no prices are fetched):\n"
        "  --newspaper FILE    file the briefing FILE as today's edition and\n"
        "                      render a newspaper page (today + yesterday)\n"
        "  --editions DIR      edition archive (default %s)\n"
        "  --html FILE         newspaper page to write (default %s)\n"
        "  --edition-time T    edition time label (default %s)\n"
        "  --date YYYY-MM-DD   edition date (default: today in NZ)\n",
        DEFAULT_STOCKS, DEFAULT_MARKET, DEFAULT_EDITIONS, DEFAULT_HTML,
        DEFAULT_EDITION_TIME);
}

/* Parse command-line options. Returns 1 on success, 0 to exit. */
static int parse_args(int argc, char **argv, Options *opts, int *exit_code) {
    opts->stocks_path = DEFAULT_STOCKS;
    opts->market_path = DEFAULT_MARKET;
    opts->output_path = NULL;
    opts->offline = 0;
    opts->newspaper_path = NULL;
    opts->editions_dir = DEFAULT_EDITIONS;
    opts->html_path = DEFAULT_HTML;
    opts->edition_time = DEFAULT_EDITION_TIME;
    opts->date_override = NULL;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        int has_value = i + 1 < argc;

        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            usage(stdout);
            *exit_code = 0;
            return 0;
        } else if (strcmp(arg, "--offline") == 0) {
            opts->offline = 1;
        } else if (strcmp(arg, "--stocks") == 0 && has_value) {
            opts->stocks_path = argv[++i];
        } else if (strcmp(arg, "--market") == 0 && has_value) {
            opts->market_path = argv[++i];
        } else if (strcmp(arg, "--output") == 0 && has_value) {
            opts->output_path = argv[++i];
        } else if (strcmp(arg, "--newspaper") == 0 && has_value) {
            opts->newspaper_path = argv[++i];
        } else if (strcmp(arg, "--editions") == 0 && has_value) {
            opts->editions_dir = argv[++i];
        } else if (strcmp(arg, "--html") == 0 && has_value) {
            opts->html_path = argv[++i];
        } else if (strcmp(arg, "--edition-time") == 0 && has_value) {
            opts->edition_time = argv[++i];
        } else if (strcmp(arg, "--date") == 0 && has_value) {
            opts->date_override = argv[++i];
        } else {
            fprintf(stderr, "Unknown or incomplete option: %s\n\n", arg);
            usage(stderr);
            *exit_code = 1;
            return 0;
        }
    }
    return 1;
}

static void pause_ms(long ms) {
    struct timespec gap = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&gap, NULL);
}

/* Fetch (or skip) a quote for every symbol in a list. */
static void collect_quotes(const Watchlist *list, Quote *quotes,
                           int offline, const char *label) {
    for (int i = 0; i < list->count; i++) {
        const char *symbol = list->items[i].symbol;

        if (offline) {
            skip_quote(symbol, &quotes[i]);
            continue;
        }

        if (i > 0) pause_ms(REQUEST_GAP_MS);
        fetch_quote(symbol, &quotes[i]);

        fprintf(stderr, "  [%s %d/%d] %-12s %s%s%s\n", label, i + 1,
                list->count, symbol, quote_status_label(quotes[i].status),
                quotes[i].status == QUOTE_OK ? "" : " - ",
                quotes[i].status == QUOTE_OK ? "" : quotes[i].error);
    }
}


/* ------------------------------------------------------------------ */
/* Newspaper mode                                                      */
/* ------------------------------------------------------------------ */

/* Read a whole file into a NUL-terminated buffer. NULL if missing. */
static char *read_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;

    size_t cap = 8192, len = 0;
    char *buf = malloc(cap);
    if (!buf) { fclose(file); return NULL; }

    size_t n;
    while ((n = fread(buf + len, 1, cap - len - 1, file)) > 0) {
        len += n;
        if (cap - len - 1 == 0) {
            char *bigger = realloc(buf, cap * 2);
            if (!bigger) { free(buf); fclose(file); return NULL; }
            buf = bigger;
            cap *= 2;
        }
    }
    buf[len] = '\0';
    fclose(file);
    return buf;
}

static int write_file(const char *path, const char *text) {
    FILE *file = fopen(path, "wb");
    if (!file) return 0;
    fputs(text, file);
    return fclose(file) == 0;
}

/* Parse YYYY-MM-DD into a struct tm at midday (safe across DST). */
static int parse_date(const char *text, struct tm *out) {
    int y, m, d;
    if (!text || sscanf(text, "%4d-%2d-%2d", &y, &m, &d) != 3) return 0;
    if (m < 1 || m > 12 || d < 1 || d > 31) return 0;
    memset(out, 0, sizeof(*out));
    out->tm_year = y - 1900;
    out->tm_mon = m - 1;
    out->tm_mday = d;
    out->tm_hour = 12;
    out->tm_isdst = -1;
    return mktime(out) != (time_t)-1;
}

/* Shift a midday date by a number of days; mktime normalises it. */
static void shift_days(struct tm *day, int delta) {
    day->tm_mday += delta;
    day->tm_hour = 12;
    day->tm_isdst = -1;
    mktime(day);
}

static void edition_path(char *buf, size_t size, const char *dir,
                         const struct tm *day) {
    char ymd[16];
    strftime(ymd, sizeof(ymd), "%Y-%m-%d", day);
    snprintf(buf, size, "%s/%s.md", dir, ymd);
}

static void html_escape_char(FILE *out, char c) {
    switch (c) {
    case '&': fputs("&amp;", out); break;
    case '<': fputs("&lt;", out); break;
    case '>': fputs("&gt;", out); break;
    case '"': fputs("&quot;", out); break;
    default: fputc(c, out);
    }
}

static void html_escape_n(FILE *out, const char *s, size_t n) {
    for (size_t i = 0; i < n && s[i]; i++) html_escape_char(out, s[i]);
}

/* Render inline Markdown: **bold**, *italic*, `code`, [text](url). */
static void render_inline(FILE *out, const char *s, size_t n) {
    size_t i = 0;
    while (i < n) {
        const char *rest = s + i;
        size_t left = n - i;

        if (left >= 2 && rest[0] == '*' && rest[1] == '*') {
            const char *end = strstr(rest + 2, "**");
            if (end && (size_t)(end - s) < n) {
                fputs("<strong>", out);
                render_inline(out, rest + 2, (size_t)(end - rest - 2));
                fputs("</strong>", out);
                i = (size_t)(end - s) + 2;
                continue;
            }
        }
        if (rest[0] == '*' && left > 1 && rest[1] != ' ') {
            const char *end = memchr(rest + 1, '*', left - 1);
            if (end) {
                fputs("<em>", out);
                render_inline(out, rest + 1, (size_t)(end - rest - 1));
                fputs("</em>", out);
                i = (size_t)(end - s) + 1;
                continue;
            }
        }
        if (rest[0] == '`') {
            const char *end = memchr(rest + 1, '`', left - 1);
            if (end) {
                fputs("<code>", out);
                html_escape_n(out, rest + 1, (size_t)(end - rest - 1));
                fputs("</code>", out);
                i = (size_t)(end - s) + 1;
                continue;
            }
        }
        if (rest[0] == '[') {
            const char *close = memchr(rest, ']', left);
            if (close && (size_t)(close - rest) + 1 < left && close[1] == '(') {
                size_t after = left - (size_t)(close - rest) - 2;
                const char *paren = memchr(close + 2, ')', after);
                if (paren) {
                    fputs("<a href=\"", out);
                    html_escape_n(out, close + 2, (size_t)(paren - close - 2));
                    fputs("\">", out);
                    render_inline(out, rest + 1, (size_t)(close - rest - 1));
                    fputs("</a>", out);
                    i = (size_t)(paren - s) + 1;
                    continue;
                }
            }
        }
        html_escape_char(out, rest[0]);
        i++;
    }
}

/* Leading spaces of a line. */
static int indent_of(const char *line) {
    int n = 0;
    while (line[n] == ' ') n++;
    return n;
}

static int is_ordered_item(const char *t) {
    int k = 0;
    while (isdigit((unsigned char)t[k])) k++;
    return k > 0 && t[k] == '.' && t[k + 1] == ' ';
}

/* A Markdown table separator row such as |---|:---:|. */
static int is_table_separator(const char *t) {
    if (*t != '|') return 0;
    for (; *t; t++)
        if (!strchr("|-: \t", *t)) return 0;
    return 1;
}

static void render_table_row(FILE *out, const char *line, int header) {
    const char *cell = line + 1; /* skip leading | */
    fputs("<tr>", out);
    while (*cell) {
        const char *end = strchr(cell, '|');
        if (!end) break;
        const char *a = cell, *b = end;
        while (a < b && *a == ' ') a++;
        while (b > a && b[-1] == ' ') b--;
        fputs(header ? "<th>" : "<td>", out);
        render_inline(out, a, (size_t)(b - a));
        fputs(header ? "</th>" : "</td>", out);
        cell = end + 1;
    }
    fputs("</tr>\n", out);
}

/*
 * Minimal Markdown-to-HTML for the briefing: headings, paragraphs,
 * bullet lists (two levels), numbered lists, tables and rules.
 * The first "# " heading becomes the edition's headline.
 */
static void render_markdown(FILE *out, const char *md) {
    enum { NONE, PARA, LIST, OLIST, TABLE } block = NONE;
    int nested = 0; /* inside a second-level <ul> */
    char *copy = strdup(md);
    if (!copy) return;

    char *line = copy;
    int done = 0;
    while (!done) {
        /* Split off one line by hand so blank lines are kept. */
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0'; else done = 1;
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[len - 1] = '\0';

        int ind = indent_of(line);
        const char *t = line + ind;
        int blank = *t == '\0';
        int bullet = !blank && (t[0] == '-' || t[0] == '*') && t[1] == ' ';
        int ordered = !blank && is_ordered_item(t);
        int table = !blank && t[0] == '|';
        int heading = t[0] == '#';
        int rule = strcmp(t, "---") == 0;

        /* Close the current block if this line does not continue it. */
        int keep = (block == PARA && !blank && !bullet && !ordered &&
                    !table && !heading && !rule) ||
                   (block == LIST && bullet) ||
                   (block == OLIST && (ordered || (bullet && ind > 0))) ||
                   (block == TABLE && table);
        if (!keep && block != NONE) {
            if (nested) { fputs("</li></ul>", out); nested = 0; }
            if (block == PARA) fputs("</p>\n", out);
            if (block == LIST) fputs("</li></ul>\n", out);
            if (block == OLIST) fputs("</li></ol>\n", out);
            if (block == TABLE) fputs("</tbody></table></div>\n", out);
            block = NONE;
        }

        if (blank) {
            /* block break only */
        } else if (strncmp(t, "### ", 4) == 0) {
            fputs("<h4>", out); render_inline(out, t + 4, strlen(t + 4));
            fputs("</h4>\n", out);
        } else if (strncmp(t, "## ", 3) == 0) {
            fputs("<h3>", out); render_inline(out, t + 3, strlen(t + 3));
            fputs("</h3>\n", out);
        } else if (strncmp(t, "# ", 2) == 0) {
            fputs("<h2 class=\"headline\">", out);
            render_inline(out, t + 2, strlen(t + 2));
            fputs("</h2>\n", out);
        } else if (rule) {
            fputs("<hr>\n", out);
        } else if (table) {
            if (is_table_separator(t)) {
                /* alignment row: nothing to draw */
            } else if (block != TABLE) {
                fputs("<div class=\"table\"><table><thead>", out);
                render_table_row(out, t, 1);
                fputs("</thead><tbody>\n", out);
                block = TABLE;
            } else {
                render_table_row(out, t, 0);
            }
        } else if (bullet || ordered) {
            const char *text = bullet ? t + 2 : strchr(t, ' ') + 1;
            int sub = ind > 0 && block != NONE;
            if (block == NONE) {
                fputs(ordered ? "<ol><li>" : "<ul><li>", out);
                block = ordered ? OLIST : LIST;
            } else if (sub && !nested) {
                fputs("<ul><li>", out);
                nested = 1;
            } else if (sub) {
                fputs("</li><li>", out);
            } else if (nested) {
                fputs("</li></ul></li><li>", out);
                nested = 0;
            } else {
                fputs("</li><li>", out);
            }
            render_inline(out, text, strlen(text));
        } else {
            if (block == PARA) fputc(' ', out);
            else { fputs("<p>", out); block = PARA; }
            render_inline(out, t, strlen(t));
        }

        if (!done) line = nl + 1;
    }

    if (nested) fputs("</li></ul>", out);
    if (block == PARA) fputs("</p>\n", out);
    if (block == LIST) fputs("</li></ul>\n", out);
    if (block == OLIST) fputs("</li></ol>\n", out);
    if (block == TABLE) fputs("</tbody></table></div>\n", out);
    free(copy);
}

static void print_newspaper_css(FILE *out) {
    fputs(
"<style>\n"
":root{--paper:#f6f1e7;--ink:#1b1a17;--muted:#5d5a52;--rule:#1b1a17;"
"--accent:#8a1c1c;--soft:#e8e0cf}\n"
"@media (prefers-color-scheme:dark){:root{--paper:#16150f;--ink:#ece6d8;"
"--muted:#a7a091;--rule:#ece6d8;--accent:#e07b6b;--soft:#2a281f}}\n"
"*{box-sizing:border-box}\n"
"body{margin:0;background:var(--paper);color:var(--ink);"
"font:17px/1.55 Georgia,'Times New Roman',serif}\n"
".page{max-width:1100px;margin:0 auto;padding:16px}\n"
".masthead{text-align:center;border-bottom:4px double var(--rule);"
"padding-bottom:8px}\n"
".masthead h1{font:900 clamp(2rem,7vw,4.2rem)/1 'Old English Text MT',"
"'UnifrakturMaguntia',Georgia,serif;margin:8px 0;letter-spacing:.5px}\n"
".dateline{display:flex;justify-content:space-between;flex-wrap:wrap;"
"gap:4px 16px;border-top:1px solid var(--rule);"
"border-bottom:1px solid var(--rule);padding:4px 0;font-size:.8rem;"
"text-transform:uppercase;letter-spacing:1px}\n"
".edition{margin-top:20px}\n"
".edition-label{font:700 .8rem/1 sans-serif;text-transform:uppercase;"
"letter-spacing:2px;color:var(--accent);border-bottom:2px solid var(--rule);"
"padding-bottom:6px}\n"
".columns{column-count:2;column-gap:32px;column-rule:1px solid var(--soft)}\n"
"@media (max-width:760px){.columns{column-count:1}}\n"
"h2.headline{column-span:all;font-size:clamp(1.6rem,4.5vw,2.6rem);"
"line-height:1.1;margin:12px 0 8px}\n"
"h3{column-span:all;font-size:1.25rem;border-top:2px solid var(--rule);"
"border-bottom:1px solid var(--rule);padding:4px 0;margin:20px 0 10px;"
"text-transform:uppercase;letter-spacing:1px}\n"
"h4{font-size:1.08rem;margin:14px 0 4px;break-after:avoid}\n"
"p,li{text-align:justify;hyphens:auto}\n"
"ul,ol{padding-left:1.2em}\n"
"li{margin:3px 0;break-inside:avoid}\n"
"a{color:var(--accent)}\n"
".table{column-span:all;overflow-x:auto;margin:10px 0}\n"
"table{border-collapse:collapse;width:100%;font:14px/1.35 sans-serif}\n"
"th,td{border-bottom:1px solid var(--soft);padding:4px 6px;text-align:left;"
"white-space:nowrap}\n"
"th{border-bottom:2px solid var(--rule)}\n"
".yesterday{opacity:.92}\n"
".missing{font-style:italic;color:var(--muted)}\n"
"footer{margin:28px 0 12px;border-top:4px double var(--rule);padding-top:8px;"
"font-size:.8rem;color:var(--muted);text-align:center}\n"
"</style>\n", out);
}

static void print_edition(FILE *out, const char *label, const char *css_class,
                          const char *markdown, const char *missing_note) {
    fprintf(out, "<section class=\"edition %s\">\n", css_class);
    fputs("<div class=\"edition-label\">", out);
    html_escape_n(out, label, strlen(label));
    fputs("</div>\n<div class=\"columns\">\n", out);
    if (markdown) {
        render_markdown(out, markdown);
    } else {
        fputs("<p class=\"missing\">", out);
        html_escape_n(out, missing_note, strlen(missing_note));
        fputs("</p>\n", out);
    }
    fputs("</div>\n</section>\n", out);
}

static int write_newspaper(const char *path, const struct tm *today,
                           const struct tm *yesterday, const char *edition_time,
                           const char *today_md, const char *yesterday_md) {
    FILE *out = fopen(path, "w");
    if (!out) return 0;

    char long_today[64], long_yday[64], today_label[128], yday_label[128];
    strftime(long_today, sizeof(long_today), "%A %e %B %Y", today);
    strftime(long_yday, sizeof(long_yday), "%A %e %B %Y", yesterday);
    snprintf(today_label, sizeof(today_label), "Today's edition: %s, %s NZ",
             long_today, edition_time);
    snprintf(yday_label, sizeof(yday_label), "Yesterday's edition: %s, %s NZ",
             long_yday, edition_time);

    fputs("<!doctype html>\n<html lang=\"en-NZ\">\n<head>\n"
          "<meta charset=\"utf-8\">\n"
          "<meta name=\"viewport\" content=\"width=device-width,"
          "initial-scale=1\">\n", out);
    fprintf(out, "<title>Daily Stock Briefing, %s</title>\n", long_today);
    print_newspaper_css(out);
    fputs("</head>\n<body>\n<div class=\"page\">\n"
          "<header class=\"masthead\">\n"
          "<h1>The Daily Stock Briefing</h1>\n<div class=\"dateline\">", out);
    fprintf(out, "<span>%s</span><span>%s edition, Pacific/Auckland</span>"
            "<span>NZX &middot; ASX &middot; Wall Street</span>",
            long_today, edition_time);
    fputs("</div>\n</header>\n", out);

    print_edition(out, today_label, "today", today_md,
                  "Today's briefing has not been filed yet.");
    print_edition(out, yday_label, "yesterday", yesterday_md,
                  "No edition was filed yesterday.");

    fputs("<footer>Research, not personal financial advice. Prices are "
          "delayed; verify anything important.</footer>\n"
          "</div>\n</body>\n</html>\n", out);
    return fclose(out) == 0;
}

/* Make a directory and its parents (like mkdir -p). */
static int make_dirs(const char *path) {
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(buf, 0755) != 0 && errno != EEXIST) return 0;
        *p = '/';
    }
    return mkdir(buf, 0755) == 0 || errno == EEXIST;
}

/* Make the parent directory of a file path. */
static int make_parent_dirs(const char *file_path) {
    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", file_path);
    char *slash = strrchr(buf, '/');
    if (!slash) return 1;
    *slash = '\0';
    return make_dirs(buf);
}

/*
 * File the briefing as today's edition (editions/YYYY-MM-DD.md), then
 * render the newspaper page with today's and yesterday's editions.
 */
static int run_newspaper(const Options *opts) {
    struct tm today, yesterday;

    if (opts->date_override) {
        if (!parse_date(opts->date_override, &today)) {
            fprintf(stderr, "Bad --date (want YYYY-MM-DD): %s\n",
                    opts->date_override);
            return 1;
        }
    } else {
        time_t now = time(NULL);
        localtime_r(&now, &today);
        today.tm_hour = 12;
        today.tm_min = today.tm_sec = 0;
        today.tm_isdst = -1;
        mktime(&today);
    }
    yesterday = today;
    shift_days(&yesterday, -1);

    char *briefing = read_file(opts->newspaper_path);
    if (!briefing) {
        fprintf(stderr, "Cannot read briefing %s\n", opts->newspaper_path);
        return 1;
    }

    if (!make_dirs(opts->editions_dir)) {
        fprintf(stderr, "Cannot create %s\n", opts->editions_dir);
        free(briefing);
        return 1;
    }

    char today_file[1100], yday_file[1100];
    edition_path(today_file, sizeof(today_file), opts->editions_dir, &today);
    edition_path(yday_file, sizeof(yday_file), opts->editions_dir, &yesterday);

    if (!write_file(today_file, briefing)) {
        fprintf(stderr, "Cannot write %s\n", today_file);
        free(briefing);
        return 1;
    }
    fprintf(stderr, "Filed today's edition as %s\n", today_file);

    char *yday = read_file(yday_file);
    if (yday)
        fprintf(stderr, "Found yesterday's edition %s\n", yday_file);
    else
        fprintf(stderr, "No edition for yesterday (%s)\n", yday_file);

    int ok = make_parent_dirs(opts->html_path) &&
             write_newspaper(opts->html_path, &today, &yesterday,
                             opts->edition_time, briefing, yday);
    if (ok)
        fprintf(stderr, "Newspaper written to %s\n", opts->html_path);
    else
        fprintf(stderr, "Cannot write %s\n", opts->html_path);

    /* Archive a copy of the page beside the edition: YYYY-MM-DD.html. */
    char archive_html[1100];
    snprintf(archive_html, sizeof(archive_html), "%.*s.html",
             (int)(strlen(today_file) - 3), today_file);
    if (ok && write_newspaper(archive_html, &today, &yesterday,
                              opts->edition_time, briefing, yday))
        fprintf(stderr, "Archived page as %s\n", archive_html);
    else if (ok) {
        fprintf(stderr, "Cannot write %s\n", archive_html);
        ok = 0;
    }

    free(briefing);
    free(yday);
    return ok ? 0 : 1;
}

/* Main program */
int main(int argc, char **argv) {
    Options opts;
    int exit_code = 0;

    if (!parse_args(argc, argv, &opts, &exit_code))
        return exit_code;

    /* All human-facing times are shown in New Zealand time. */
    setenv("TZ", "Pacific/Auckland", 1);
    tzset();

    if (opts.newspaper_path)
        return run_newspaper(&opts);

    fprintf(stderr, "Starting daily stock briefing data collection...\n");

    /* Large arrays live on the heap, not the stack. */
    Watchlist *stocks = calloc(1, sizeof(*stocks));
    Watchlist *market = calloc(1, sizeof(*market));
    Quote *stock_quotes = calloc(MAX_STOCKS, sizeof(*stock_quotes));
    Quote *market_quotes = calloc(MAX_STOCKS, sizeof(*market_quotes));

    if (!stocks || !market || !stock_quotes || !market_quotes) {
        fprintf(stderr, "Out of memory.\n");
        exit_code = 1;
        goto cleanup;
    }

    if (read_stocks(opts.stocks_path, stocks) <= 0) {
        fprintf(stderr, "Stock watchlist is empty.\n");
        exit_code = 1;
        goto cleanup;
    }

    /* The market list is optional: the briefing still works without it. */
    if (read_stocks(opts.market_path, market) < 0)
        fprintf(stderr, "Continuing without market indices.\n");

    curl_global_init(CURL_GLOBAL_DEFAULT);

    fprintf(stderr, "Fetching market snapshot (%d symbols)...\n",
            market->count);
    collect_quotes(market, market_quotes, opts.offline, "market");

    fprintf(stderr, "Fetching watchlist snapshot (%d symbols)...\n",
            stocks->count);
    collect_quotes(stocks, stock_quotes, opts.offline, "stock");

    curl_global_cleanup();

    RunInfo info = {
        .generated_at = time(NULL),
        .offline = opts.offline,
        .stocks_path = opts.stocks_path,
        .market_path = opts.market_path,
    };

    print_research_pack(stdout, &info, stocks, stock_quotes,
                        market, market_quotes);

    if (opts.output_path) {
        FILE *file = fopen(opts.output_path, "w");
        if (!file) {
            fprintf(stderr, "Cannot write %s\n", opts.output_path);
            exit_code = 1;
            goto cleanup;
        }
        print_research_pack(file, &info, stocks, stock_quotes,
                            market, market_quotes);
        if (fclose(file) != 0) {
            fprintf(stderr, "Error writing %s\n", opts.output_path);
            exit_code = 1;
            goto cleanup;
        }
        fprintf(stderr, "Research input pack written to %s\n",
                opts.output_path);
    }

    fprintf(stderr, "Done.\n");

cleanup:
    free(stocks);
    free(market);
    free(stock_quotes);
    free(market_quotes);
    return exit_code;
}
