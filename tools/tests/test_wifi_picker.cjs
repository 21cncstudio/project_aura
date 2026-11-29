'use strict';
// Run against the ESP-IDF HTTP lab in serve mode with Playwright installed.
const assert = require('node:assert/strict');
const { chromium } = require('playwright');
const base = 'http://127.0.0.1:18080';
async function checkFallback(browser, blockPicker) {
    const context = await browser.newContext({javaScriptEnabled: blockPicker});
    try {
        const page = await context.newPage();
        if (blockPicker) {
            await page.route('**/wifi?picker=1', route => route.abort());
        }
        let saves = 0;
        page.on('request', req => {
            if (req.url() === base + '/save' && req.method() === 'POST') saves++;
        });
        await page.goto(base + '/');
        const ssid = page.getByLabel('Network name (SSID)');
        const connect = page.getByRole('button', {name:'Connect', exact:true});
        await page.getByLabel('Password').fill('test-only-password');
        assert(await ssid.isVisible());
        await connect.click();
        assert(await ssid.evaluate(el => document.activeElement === el && el.validity.valueMissing));
        assert.equal(saves, 0);
        await ssid.fill(blockPicker ? 'Lost picker' : 'Manual without JavaScript');
        const saved = page.waitForResponse(r => r.url() === base + '/save');
        const confirmed = page.waitForResponse(r => r.url() === base + '/wifi/confirm');
        await connect.click();
        assert.equal((await saved).status(), 200);
        assert.equal(saves, 1);
        if (!blockPicker) await page.getByRole('button', {name:'Connect to Wi-Fi'}).click();
        assert.equal((await confirmed).status(), 200);
    } finally { await context.close(); }
}

async function checkStoppedSave(browser) {
    const page = await browser.newPage();
    page.setDefaultTimeout(9000);
    try {
        await page.goto(base + '/wifi');
        await page.getByRole('button', {name:/Home & Studio/}).click();
        const password = page.getByLabel('Password', {exact:true});
        await password.fill('test-only-password');
        const scanPath = '**/wifi?choices=1&scan=1';
        const scanStarted = page.waitForRequest(scanPath);
        await page.route(scanPath, () => {}, {times:1});
        await page.getByRole('link', {name:'Rescan'}).click();
        await scanStarted;
        const scanAborted = page.waitForEvent('requestfailed', {
            predicate: req => req.url().endsWith('/wifi?choices=1&scan=1')
        });
        const saveStarted = page.waitForRequest('**/save');
        await page.route('**/save', () => {}, {times:1});
        await page.getByRole('button', {name:'Connect', exact:true}).click({noWaitAfter:true});
        await saveStarted;
        await scanAborted;
        const session = await page.context().newCDPSession(page);
        await session.send('Page.stopLoading');
        const nextScan = page.waitForRequest(scanPath);
        await page.route(scanPath, route => route.fulfill({status:503}), {times:1});
        await page.getByRole('link', {name:'Rescan'}).click();
        await nextScan;
        await page.getByRole('status').filter({hasText:/Could not start a scan/}).waitFor();
        assert.equal(await page.getByLabel('Network name (SSID)').inputValue(), 'Home & Studio');
        assert.equal(await password.inputValue(), 'test-only-password');
        const retry = page.waitForResponse(r => r.url() === base + '/save');
        await page.getByRole('button', {name:'Connect', exact:true}).click();
        assert.equal((await retry).status(), 200);
    } finally { await page.close(); }
}

async function checkScanCancellation(browser) {
    const page = await browser.newPage();
    page.setDefaultTimeout(9000);
    try {
        await page.goto(base + '/wifi');
        await page.getByRole('button', {name:/Home & Studio/}).click();
        await page.getByLabel('Password', {exact:true}).fill('test-only-password');
        const scan = page.locator('#scan');
        const scanPath = '**/wifi?choices=1&scan=1';
        await page.route(scanPath, () => {});
        await page.evaluate(() => {
            // Keep the document alive so navigation cannot cancel the XHR for the app.
            document.querySelector('form').addEventListener('submit', e => e.preventDefault(), {once:true});
            const open = XMLHttpRequest.prototype.open;
            XMLHttpRequest.prototype.open = function (...args) {
                XMLHttpRequest.prototype.open = open;
                window.firstPendingScan = this;
                return open.apply(this, args);
            };
        });
        const first = page.waitForRequest(scanPath);
        await scan.click();
        await first;
        await page.getByRole('button', {name:'Connect', exact:true}).click();
        assert.equal(await page.evaluate(() => window.firstPendingScan.readyState), 0, 'submit must abort the pending scan');

        const second = page.waitForRequest(scanPath);
        await scan.click();
        await second;
        // Deliver a late completion from the cancelled request while the new scan is pending.
        await page.evaluate(() => window.firstPendingScan.dispatchEvent(new Event('error')));
        assert.equal(await scan.getAttribute('aria-disabled'), 'true', 'a stale callback must leave the new scan active');
        assert.equal(await page.getByRole('status').textContent(), '');
    } finally { await page.close(); }
}

async function run() {
    const browser = await chromium.launch({executablePath: process.env.CHROME_PATH || undefined});
    try {
        const page = await browser.newPage({viewport:{width:360,height:740}});
        page.setDefaultTimeout(9000);
        const initial = await page.goto(base + '/wifi');
        const bytes = (await initial.body()).length;
        assert.equal(initial.status(), 200);
        assert(bytes < 1286, 'keep room for the HTTP headers');
        const network = name => page.getByRole('button', {name: new RegExp(name)});
        const field = page.getByLabel('Network name (SSID)', {exact:true});
        await network('Home & Studio').click();
        assert.equal(await field.inputValue(), 'Home & Studio');
        assert(await field.isHidden());
        await network('Guest').click();
        assert.equal(await field.inputValue(), 'Guest');
        assert(await page.getByLabel('Password', {exact:true}).isDisabled());
        await network('Office').click();
        assert.equal(await field.inputValue(), 'Office');
        assert.equal(await page.locator('#auth-mode').inputValue(), 'enterprise');
        assert(await page.getByLabel('EAP Method').isVisible());
        await page.goto(base + '/wifi');
        await network('Home & Studio').click();
        const password = page.getByLabel('Password', {exact:true});
        await password.fill('test-only-password');
        const rescan = page.getByRole('link', {name:'Rescan'});
        const status = page.getByRole('status');
        const startScan = '**/wifi?choices=1&scan=1';
        const failedStart = /Could not start a scan/;
        let unexpectedPolls = 0;
        const cachedList = '**/wifi?choices=1';
        await page.route(cachedList, route => { unexpectedPolls++; return route.continue(); });
        await page.route(startScan, route => route.fulfill({status:503}), {times:1});
        await rescan.click();
        await status.filter({hasText:failedStart}).waitFor();
        await page.route(startScan, route => route.abort(), {times:1});
        await rescan.click();
        await status.filter({hasText:failedStart}).waitFor();
        assert(await network('Home & Studio').isVisible());
        assert.equal(await field.inputValue(), 'Home & Studio');
        assert.equal(await password.inputValue(), 'test-only-password');
        assert.equal(unexpectedPolls, 0);
        await page.unroute(cachedList);
        await page.route(startScan, route => route.fulfill({status:202}), {times:1});
        await page.route(cachedList, route => route.fulfill({status:503}), {times:1});
        await rescan.click();
        await status.filter({hasText:/Scan results unavailable/}).waitFor();
        assert(await network('Home & Studio').isVisible());
        let calls = 0;
        let finishScan;
        const result = new Promise(r => { finishScan = r; });
        const special = 'Дом <&> " café';
        const results = '<button class="network-item" data-kind="Secure" data-rssi="-56">Дом &lt;&amp;&gt; &quot; café</button><br data-aura-choices>';
        await page.route('**/wifi?choices=*', async route => {
            if (++calls === 1) {
                assert(new URL(route.request().url()).searchParams.has('scan'));
                await route.fulfill({status:202,body:'Scanning'});
            } else {
                assert(!new URL(route.request().url()).searchParams.has('scan'));
                await result;
                await route.fulfill({status:200,contentType:'text/html; charset=utf-8',body:results});
            }
        });
        await page.getByRole('link',{name:'Rescan'}).click();
        await page.getByRole('button', {name:'Enter network name manually'}).click();
        assert(await field.evaluate(el => document.activeElement === el));
        await field.fill('Typing while scanning');
        finishScan();
        const specialButton=page.getByRole('button',{name:/Дом/});
        await specialButton.waitFor();
        assert.equal(await status.textContent(), '');
        assert.equal(await field.inputValue(), 'Typing while scanning');
        assert.equal(await password.inputValue(), 'test-only-password');
        await specialButton.click();
        assert.equal(await field.inputValue(), special);
        assert.equal(await password.inputValue(), '');
        await password.fill('test-only-password');
        const saved=page.waitForResponse(r=>r.url()===base+'/save');
        const confirmed=page.waitForResponse(r=>r.url()===base+'/wifi/confirm');
        await page.getByRole('button',{name:'Connect',exact:true}).click();
        assert.equal((await saved).status(),200);
        assert.equal((await confirmed).status(),200);
        await checkFallback(browser, false);
        await checkFallback(browser, true);
        await checkStoppedSave(browser);
        await checkScanCancellation(browser);
        console.log('PASS: selection, open and Enterprise, rescan, literal SSID, Save and confirm without JS or picker, Stop and retry. HTML bytes: '+bytes);
    } finally { await browser.close(); }
}
run().catch(err=>{console.error(err);process.exitCode=1;});
