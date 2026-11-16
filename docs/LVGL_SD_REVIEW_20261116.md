# Optional SD retries and LVGL timeout attribution, 2026-11-16

Owner requested investigation of the recurring 7-inch LVGL timeout and less log noise for an optional absent SD card. RTC battery-low was confirmed by the owner as a battery needing replacement; preserve that hardware warning rather than change firmware to hide it. Large common refactor remains excluded.

## SD behavior

Previously a timeout from the initial mount scheduled recovery forever: 5 s, 30 s, 60 s and then every 5 min. On the known no-card 4.3 board this produced 422 attempts and 844 SDK E-level lines in the retained qualification-3 serial interval. A new regression failed on the old source with recovery_pending unexpectedly true; raw failure retained under build/lvgl-sd-review-20261116/sd-before.log.

An optional card that never responded now stays NotDetected with no scheduled background attempts and no fault-blocked flag. Reconnect or reboot probes again, including after a card is inserted. A known-card timeout is classified as a fault and retains automatic recovery/backoff. CRC/invalid-response and filesystem failures are not reclassified as absence. Manual reconnect, cleanup failures, media identity changes and existing-history overwrite protections remain tested.

The SDK's first mount/FatFs error output remains intact. This patch removes the infinite absent-card retries, not all initial serial evidence, and does not temporarily/global-mute SDK logging or format a card. The user-facing app result remains one informational optional-card message.

## LVGL: attribution, not an unproven fix

Two isolated runtime mutex failures were observed on 7, Nov15 10:05 and Nov16 about 01:43, in separate boot epochs. The older counter had no caller or owner information. Neither event established a persistent display hang. The Nov15 JTAG freeze/reset is a separate retained incident. No debugger will be used for the new runtime trial.

A named lock entry point keeps the existing recursive semaphore and deadlines, including 500 ms normal UI and explicit logo accounting. UiController supplies its function name. If a normal acquire fails, an immediate retained LVGL warning records requesting site/task, actual elapsed wait/deadline, observed owner class, current timer/touch/flush phase, and timer-handler age. It neither walks another task's stack/name nor exposes a new remote control/debug endpoint. A small atomic RAII phase marker restores enclosing phases on nested callbacks and early returns; no new interrupt-disabled spinlock or heap allocation.

owner_now and phase_now are deadline observations, not proof that one owner held the mutex for the entire wait. A released/changed/unknown owner is explicitly possible. No claim that timeout cause is fixed; do not lengthen the deadline or suppress the existing heartbeat warning to pass qualification. Legacy v8 receives only an API-compatibility wrapper; native profiles use LVGL 9.6.

## Existing solutions reviewed

- Official LVGL threading guidance requires serialization around LVGL calls and timer handling: https://lvgl.io/docs/open/9.4/details/integration/overview/threading ; inspected local pinned LVGL timer implementation and port.
- ESP-IDF FreeRTOS mutex-holder API permits a bounded owner observation: https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/freertos_idf.html . Existing project atomic diagnostics reused instead of a new ownership/scheduling subsystem.
- ESP-IDF FAT mount wrappers report initialization outcomes but do not know that this product's SD is optional: https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/storage/fatfs.html . Existing SdCardPolicy recovery state machine extended rather than introducing another storage library.
- SDK tag-level log filtering was considered: https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/system/log.html . Not chosen because preserving the first genuine mount/FatFs error is preferable to suppressing a whole tag during an unknown-card probe.
- Separate firmware-hub has the same recovery/counter limitations; no suitable already-implemented attribution or optional-absence policy was found there. Hub source/firmware/services unchanged. Upstream P4/FreeRTOS OSAL issue #10349 uses a different MCU/OSAL; not evidence of an applicable fix for this S3 LV_USE_OS=0 build, so no library/SDK upgrade applied.

## Validation and installation status

Targeted source checks: 31/31 native tests pass, including 26 SD recovery/policy tests and 5 LVGL counter/phase tests. Full native suite: 1220/1220 passed across 10 environments; EEZ postprocess --check passed. Both IDF builds are pending. Evidence under build/lvgl-sd-review-20261116; future exact candidate material under release-staging/1.2.1-20261115/qualification-4. Devices remain on qualification-3 until a separately recorded verified installation. No publication performed.
