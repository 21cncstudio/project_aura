(function () {
    'use strict';
    var list = document.getElementById('list');
    var scan = document.getElementById('scan');
    var manual = document.getElementById('manual');
    var ssid = document.getElementById('ssid');
    var password = document.getElementById('pass');
    var status = document.createElement('p');
    status.setAttribute('role', 'status');
    status.className = 'scan-status';
    list.parentNode.insertBefore(status, list);
    var selected = null;
    var manualEntry = document.createElement('button');
    manualEntry.type = 'button';
    manualEntry.className = 'manual-entry';
    manualEntry.textContent = 'Enter network name manually';
    manualEntry.hidden = true;
    manual.parentNode.insertBefore(manualEntry, manual);
    var activeRequest = null;
    var timer;

    function updateSelection() {
        var rows = list.querySelectorAll('button');
        for (var i = 0; i < rows.length; i++) {
            rows[i].setAttribute('aria-pressed', String(!!selected && rows[i].value === selected.name));
        }
        manual.hidden = !!selected;
        manualEntry.hidden = !selected;
        password.disabled = !!selected && selected.kind === 'Open';
        document.getElementById('key').hidden = password.disabled;
    }

    function choose(network) {
        if (network.kind === 'Enterprise') {
            window.location.href = '/wifi?networks=1#enterprise=' + encodeURIComponent(network.name);
            return;
        }
        if (ssid.value !== network.name || network.kind === 'Open') password.value = '';
        selected = network;
        ssid.value = network.name;
        updateSelection();
    }

    function span(className, text) {
        var el = document.createElement('span');
        el.className = className;
        el.textContent = text;
        return el;
    }

    function makeRow(network, rssi) {
        var row = document.createElement('button');
        row.type = 'button';
        row.className = 'network';
        row.value = network.name;
        row.appendChild(span('dot', ''));
        row.appendChild(span('name', network.name));
        row.appendChild(span('meta', network.kind === 'Secure' ? 'Secured' : network.kind));
        var strength = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -77 ? 2 : 1;
        var signal = span('signal', '');
        signal.setAttribute('aria-label', 'Signal ' + strength + ' of 4');
        for (var i = 1; i <= 4; i++) {
            var bar = document.createElement('i');
            if (i > strength) bar.className = 'off';
            signal.appendChild(bar);
        }
        row.appendChild(signal);
        row.addEventListener('click', function () { choose(network); });
        return row;
    }

    function showNetworks(doc) {
        var rows = doc ? doc.querySelectorAll('button.network-item') : [];
        var fragment = document.createDocumentFragment();
        var stillListed = false;
        for (var i = 0; i < rows.length; i++) {
            var network = {name: rows[i].textContent, kind: rows[i].getAttribute('data-kind')};
            var rssi = Number(rows[i].getAttribute('data-rssi'));
            if (!network.name || ['Open', 'Secure', 'Enterprise'].indexOf(network.kind) < 0 || !isFinite(rssi)) continue;
            fragment.appendChild(makeRow(network, rssi));
            if (selected && selected.name === network.name && selected.kind === network.kind) stillListed = true;
        }
        list.textContent = fragment.firstChild ? '' : 'No networks found. Try Rescan or enter a name below.';
        list.appendChild(fragment);
        if (!stillListed) selected = null;
        updateSelection();
    }

    function enableRescan() {
        scan.textContent = 'Rescan';
        scan.removeAttribute('aria-disabled');
    }

    function load(rescan, attempt) {
        if (!attempt) status.textContent = '';
        scan.textContent = 'Scanning…';
        scan.setAttribute('aria-disabled', 'true');
        var xhr = new XMLHttpRequest();
        activeRequest = xhr;
        function finish() {
            if (activeRequest !== xhr) return;
            activeRequest = null;
            var error = 'Scan results unavailable. Try Rescan again.';
            var retry = false;
            if (rescan) {
                retry = xhr.status === 202;
                error = 'Could not start a scan. Try Rescan again.';
            } else if (xhr.status === 200) {
                try {
                    var doc = new DOMParser().parseFromString(xhr.responseText, 'text/html');
                    if (!doc.querySelector('[data-aura-choices]')) throw new Error('Incomplete list');
                    showNetworks(doc);
                    error = '';
                } catch (err) { retry = true; }
            } else { retry = xhr.status !== 503; }
            if (retry && attempt < 5) {
                timer = setTimeout(function () { load(false, attempt + 1); }, xhr.status === 202 ? 2000 : 3000);
                return;
            }
            status.textContent = error;
            if (error && !list.querySelector('button')) list.textContent = '';
            enableRescan();
        }
        xhr.onload = xhr.onerror = xhr.ontimeout = finish;
        try {
            xhr.open('GET', '/wifi?choices=1' + (rescan ? '&scan=1' : ''), true);
            xhr.timeout = 6000;
            xhr.send();
        } catch (err) { finish(); }
    }

    function clearSelection() {
        selected = null;
        updateSelection();
    }
    manualEntry.addEventListener('click', function () {
        clearSelection();
        ssid.focus();
    });
    ssid.addEventListener('input', clearSelection);
    ssid.addEventListener('invalid', clearSelection);
    scan.addEventListener('click', function (event) {
        event.preventDefault();
        if (!scan.hasAttribute('aria-disabled')) load(true, 0);
    });
    document.querySelector('form').addEventListener('submit', function () {
        clearTimeout(timer);
        var pending = activeRequest;
        activeRequest = null;
        if (pending) pending.abort();
        enableRescan();
    });
    list.textContent = 'Looking for networks…';
    load(false, 0);
})();
