'use strict';
// Run against the ESP-IDF HTTP lab in serve mode with Playwright installed.
const assert = require('node:assert/strict');
const { chromium } = require('playwright');
const base = 'http://127.0.0.1:18080';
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
        assert.equal(await page.locator('details').getAttribute('open'), null);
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
        await page.getByText('Enter network name manually').click();
        await field.fill('Typing while scanning');
        finishScan();
        const specialButton=page.getByRole('button',{name:/Дом/});
        await specialButton.waitFor();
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
        const fallback = await browser.newContext({javaScriptEnabled:false});
        const plain = await fallback.newPage();
        await plain.goto(base + '/');
        await plain.getByText('Enter network name manually').click();
        await plain.getByLabel('Network name (SSID)').fill('Hidden test');
        await plain.getByLabel('Password').fill('test-only-password');
        const manualSave=plain.waitForResponse(r=>r.url()===base+'/save');
        await plain.getByRole('button',{name:'Connect',exact:true}).click();
        assert.equal((await manualSave).status(),200);
        await plain.getByRole('button',{name:'Connect to Wi-Fi'}).waitFor();
        console.log('PASS: selection, open network, Enterprise, rescan while editing, literal SSID, Save and manual setup without JS. HTML bytes: '+bytes);
    } finally { await browser.close(); }
}
run().catch(err=>{console.error(err);process.exitCode=1;});
