// Rasterises Barlow Condensed into assets/font.bin. Only needed if the font or sizes change.
// Usage: node tools/bake-font.mjs <path to playwright-core/index.mjs> <path to a Chromium binary>
import { readFileSync, writeFileSync } from 'node:fs';
const [, , playwright, executablePath] = process.argv;
const { chromium } = await import(playwright);
const here = new URL('..', import.meta.url);
const font = (n) => `data:font/woff2;base64,${readFileSync(new URL(`../assets/fonts/${n}`, here)).toString('base64')}`;
const SIZES = [['600', 34], ['800 italic', 58], ['800 italic', 98], ['800 italic', 190]];
const browser = await chromium.launch({ executablePath });
const page = await browser.newPage();
await page.setContent(`<style>@font-face{font-family:B;font-weight:600;src:url(${font('barlow-condensed-latin-600-normal.woff2')})}@font-face{font-family:B;font-weight:800;font-style:italic;src:url(${font('barlow-condensed-latin-800-italic.woff2')})}</style>`);
const out = await page.evaluate(async (sizes) => {
  for (const [w, s] of sizes) await document.fonts.load(`${w} ${s}px B`);
  const W = 2048;
  const c = Object.assign(document.createElement('canvas'), { width: W, height: 2048 });
  const x = c.getContext('2d', { willReadFrequently: true });
  x.fillStyle = '#fff';
  const table = [];
  let px = 1, py = 1, row = 0;
  for (const [w, s] of sizes) {
    x.font = `${w} ${s}px B`;
    for (let code = 32; code < 127; code++) {
      const ch = String.fromCharCode(code);
      const m = x.measureText(ch);
      const skip = ch === ' ' || (s > 150 && !/[A-Z0-9! ]/.test(ch));
      const l = Math.floor(-m.actualBoundingBoxLeft) - 1, t = Math.ceil(m.actualBoundingBoxAscent) + 1;
      const gw = skip ? 0 : Math.ceil(m.actualBoundingBoxRight) + 1 - l, gh = skip ? 0 : Math.ceil(m.actualBoundingBoxDescent) + 1 + t;
      if (px + gw + 1 > W) { px = 1; py += row + 1; row = 0; }
      if (!skip) x.fillText(ch, px - l, py + t);
      table.push([px, py, gw, gh, l, t, Math.round(m.width * 16), 0]);
      px += gw + 1;
      row = Math.max(row, gh);
    }
  }
  const h = py + row + 1;
  const d = x.getImageData(0, 0, W, h).data;
  let s = '';
  for (let i = 3; i < d.length; i += 4) s += String.fromCharCode(d[i]);
  return { table, h, atlas: btoa(s) };
}, SIZES);
await browser.close();
const head = Buffer.alloc(out.table.length * 16);
out.table.forEach((g, i) => g.forEach((v, k) => head.writeInt16LE(v > 32767 ? v - 65536 : v, i * 16 + k * 2)));
writeFileSync(new URL('assets/font.bin', here), Buffer.concat([head, Buffer.from(out.atlas, 'base64')]));
console.log(`font.bin: ${out.table.length} glyphs, atlas 2048x${out.h}`);
