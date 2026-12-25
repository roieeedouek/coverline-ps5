// Zero-dependency static server. WebHID only works on a secure origin, and
// http://localhost counts as one, so the game must be opened through this.
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { extname, join, normalize, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('.', import.meta.url));
const port = Number(process.env.PORT) || 5173;
const types = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8', '.svg': 'image/svg+xml', '.woff2': 'font/woff2',
};
const served = /^(index\.html|style\.css|(src|vendor|assets)[\\/].+)$/;

createServer(async (req, res) => {
  try {
    let path = decodeURIComponent(new URL(req.url, 'http://localhost').pathname);
    if (path === '/') path = '/index.html';
    const rel = normalize(path).replace(/^[\\/]+/, '');
    if (rel.split(sep).includes('..') || !served.test(rel)) throw new Error('not served');
    const body = await readFile(join(root, rel));
    res.writeHead(200, { 'content-type': types[extname(rel)] ?? 'application/octet-stream', 'cache-control': 'no-cache' });
    res.end(body);
  } catch {
    res.writeHead(404).end('Not found');
  }
}).listen(port, '127.0.0.1', () => {
  console.log(`\n  COVERLINE is running: http://localhost:${port}\n  Open it in Chrome or Edge on the computer the DualSense is connected to.\n`);
});
