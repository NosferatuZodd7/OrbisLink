// The browser of the checks here: Playwright where it is (in PLAYWRIGHT_AT, installed beside them, or in /opt), and its Chromium or this computer's Chrome.
import { createRequire } from 'node:module';
// How wide the page is, when it is wider than the screen: a phone's innerWidth grows with it, and says nothing.
export const tooWide = (page) => page.evaluate((screen) => { const wide = document.documentElement.scrollWidth; return wide > screen ? wide + ' px' : ''; }, page.viewportSize().width);
const from = [process.env.PLAYWRIGHT_AT + '/', import.meta.url, '/opt/'].map((place) => { try { return createRequire(place)('playwright'); } catch { try { return createRequire(place)('playwright-core'); } catch { return null; } } }).find(Boolean);
if (!from) { console.error('Playwright is needed: npm install --no-save playwright-core'); process.exit(2); }
export const open = () => from.chromium.launch().catch(() => from.chromium.launch({ channel: 'chrome' }));
