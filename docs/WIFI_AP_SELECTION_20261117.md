# Issue #164: select same-SSID access points by signal

## Confirmed cause and change

The 1.2.0 and frozen 1.2.1 candidate fc52fe511 use Arduino's default
WIFI_FAST_SCAN. ESP-IDF stops that scan at the first matching SSID, so the
existing signal sort does not compare APs on later channels. This explains the
reported channel-order preference; the separate permanent failure after an AP
rejects association has not been reproduced on hardware.

AuraNetworkManager::beginStaConnect now explicitly sets WIFI_ALL_CHANNEL_SCAN
and WIFI_CONNECT_AP_BY_SIGNAL before both personal and Enterprise connect calls.
The existing owner-task path applies this on initial connection and retries.
No blocking application pre-scan, BSSID pinning, periodic roaming, retry-budget,
authentication threshold, credential or power-save changes are introduced.
Scanning all allowed channels can add connection time compared with stopping at
the first match; an already connected station does not start periodic scans.

Official reference:
https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/wifi-driver/overview.html#station-basic-configuration

Compatibility was checked against the actual managed Arduino 3.3.12 STA.cpp:
setScanMethod/setSortMethod update the fields copied into wifi_config_t by
connect; the Enterprise overload delegates to that same path. Both ESP-IDF 6.1
profiles enable Enterprise support. The Hub's equivalent code has the same old
policy; Hub changes remain outside this ordinary-firmware task.

## Validation

The host stand executes production NetworkManager and captures the scan/sort
settings at mock SDK connect entry. A56 covers warm/cold startup and explicit
reconnect; A57 covers PEAP, TTLS and TLS plus authentication-error retries.
Existing cases that connect also check the captured policy, including automatic
link-loss recovery and saved settings. Deliberately changing the mock policy
before reconnect ensures it is reapplied, rather than inherited accidentally.

- Before the firmware change: A56 failed the two policy checks (18 pass, 2 fail).
- After the change: all 57 NetworkManager scenarios pass, 462 assertions.
- Arduino Wi-Fi overlay tests: 2/2 pass, including six SDK callback scenarios.
- Logs: build/issue164-red.log, build/issue164-green.log,
  build/issue164-overlay.log; complete stand output under
  build/issue164-20261117/{red,green}/result.log.

Real builds and exact candidate hashes are recorded separately in
D:/21cncstudio/project_aura_aq/release-staging/1.2.1-20261115/qualification-8-issue164/.
Tests prove the application's configuration/order and retry plumbing; they do
not simulate the proprietary radio driver's ranking or real EAP authentication.

## Open hardware acceptance and release boundaries

The owner currently has only one access point. Stronger-AP selection between
two same-SSID APs on different channels, and fallback after an AP rejects
association, therefore remain unverified over RF. To qualify those cases, use
two APs with matching SSID/security/password, record BSSID/channel/RSSI, exercise
initial connection and recovery, then reject association on one AP while keeping
the other available. Do not equate an ordinary one-AP connection with this test.

Issue #163 MQTT stalls and PR #162's Windows host-test failures are separate.
The large common refactor stays excluded. Publication remains paused; the old
fc52 Admin drafts must not be published as containing this correction. No issue
closure, public source push, release signing, deployment or hardware result is
implied by this source change.
