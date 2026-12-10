// Render the built briefing page at phone and desktop width and report
// script errors and sideways overflow. Usage: node scripts/check_page.js output/briefing.html
const fs = require('fs');
const { chromium } = require('playwright');
(async () => {
  const file = process.argv[2] || 'output/briefing.html';
  const html = fs.readFileSync(file, 'utf8');
  const browser = await chromium.launch();
  let bad = false;
  for (const width of [390, 1280]) {
    const page = await browser.newPage({ viewport: { width, height: 900 } });
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    await page.setContent('<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width"></head><body style="margin:0">' + html + '</body></html>');
    await page.waitForTimeout(800);
    const r = await page.evaluate(() => ({
      sw: document.documentElement.scrollWidth,
      charts: document.querySelectorAll('.chart svg path').length,
      cards: document.querySelectorAll('.card').length,
    }));
    const over = r.sw > width;
    if (errors.length || over || !r.cards) bad = true;
    console.log(`${width}px: errors=${errors.length ? errors.join('; ') : 'none'} overflow=${over ? r.sw + 'px' : 'none'} charts=${r.charts} cards=${r.cards}`);
    if (width === 390) await page.screenshot({ path: file.replace(/\.html$/, '-phone.png'), fullPage: true });
  }
  await browser.close();
  process.exit(bad ? 1 : 0);
})();
