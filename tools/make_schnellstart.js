// Baut die zweiseitigen Schnellstartanleitungen als PDF: docs/Schnellstart.pdf und docs/Quick-start.pdf
//
//   node tools/make_schnellstart.js        braucht Playwright mit Chromium
//
// Quelle: docs/schnellstart/de.html und en.html (Texte), style.css, fonts/ (Raleway). Bricht ab, wenn etwas nicht auf die Seite passt.
const { chromium } = require('playwright');
const path = require('path');
const root = path.join(__dirname, '..', 'docs');

(async () => {
  const browser = await chromium.launch();
  for (const [lang, name] of [['de', 'Schnellstart.pdf'], ['en', 'Quick-start.pdf']]) {
    const page = await browser.newPage();
    await page.goto('file://' + path.join(root, 'schnellstart', lang + '.html'));
    const problems = await page.evaluate(async () => {
      await document.fonts.ready;
      const out = [...document.images].filter(i => !i.naturalWidth).map(i => 'Bild fehlt: ' + i.getAttribute('src'));
      if (![...document.fonts].some(f => f.family.includes('Raleway') && f.status === 'loaded')) out.push('Raleway nicht geladen');
      document.querySelectorAll('.page').forEach((p, i) => {
        if (p.scrollHeight > p.clientHeight + 1 || p.scrollWidth > p.clientWidth + 1) out.push(`Seite ${i + 1} läuft über`);
        const foot = p.querySelector('.foot').getBoundingClientRect().top;
        const last = Math.max(...[...p.children].filter(c => !c.matches('.foot')).map(c => c.getBoundingClientRect().bottom));
        if (last > foot - 4) out.push(`Seite ${i + 1}: Inhalt stößt an die Fußzeile`);
      });
      return out;
    });
    if (problems.length) { console.error(lang + ': ' + problems.join(', ')); process.exitCode = 1; continue; }
    await page.pdf({ path: path.join(root, name), format: 'A4', printBackground: true, preferCSSPageSize: true });
    console.log('docs/' + name);
  }
  await browser.close();
})();
