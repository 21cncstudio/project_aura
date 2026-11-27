# Optional-module absence logs — 2026-11-12

Ordinary Aura `main` now treats a never-detected optional SEN0466/MultiGas/DAC
as a normal configuration: one neutral INFO after its initial bounded startup
probe batch, with individual probes/background retries at DEBUG. No warning,
alert or misleading `ESP_FAIL` diagnosis is emitted for expected absence.
Existing retry intervals, limits, warmup, read-only gas startup, settings,
hardware profiles, SDK/dependencies and UI/EEZ inputs remain unchanged.

## Behavior

- Gas INFO: `<tag> not detected (optional)`. It occurs at most once per driver
  initialization, including all subsequent background retry batches. The common
  SensorManager initial messages are DEBUG, so they do not duplicate the summary.
- DAC INFO: `DAC not detected (optional); fan control unavailable`, once after
  the existing five attempts at 0/1/3/10/30 seconds. Early detection chatter is DEBUG.
- Only the existing optional-address-NACK/idle-post-probe classifier qualifies
  gas absence. Required devices, timeout, low post-probe lines, bad startup
  frames and loss of a previously detected device retain WARN diagnostics.
- Gas keeps a sticky "detected once" flag; becoming absent during failed
  recovery does not turn a later failure into normal optional absence.
- GP8403 exposes whether its last probe was an address NACK. FanControl keeps
  timeout/invalid-host/probe faults separate from an absent optional DAC, and
  remembers address detection even when subsequent initialization failed.
- Previously ready DAC loss and range/output initialization errors remain
  actionable warnings. Fan output safety and restart writes are unchanged.

## Existing solutions and scope

Reused DfrGasProbeLogPolicy, StartupProbePolicy and Logger; no new retry engine,
library or user configuration switch was introduced. The sibling Hub source was
inspected and has the same older logging paths; this task changes ordinary Aura
only and performs no cross-repository merge.

The official [Espressif I2C probe contract](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/i2c.html#_CPPv416i2c_master_probe23i2c_master_bus_handle_t8uint16_ti)
distinguishes address NACK from timeout. Existing `components/aura_i2c` maps
NOT_FOUND/INVALID_RESPONSE to ESP_FAIL and preserves other errors; the patch
uses that mapping without changing bus transactions or GPIO sampling.

## Validation

Before production edits, new regression assertions failed as expected: four in
FanControl, six in the gas suite, then one manager-level duplicate-summary case.
Two gas failures reproduce four normal INFO records instead of one. Four other
gas cases establish coverage for the actual production probe-log branch, which
was previously excluded under UNIT_TEST; they are not claims that production
timeouts previously lacked warnings.

After the driver/controller fix: FanControl **13/13**, gas **37/37**, GP8403
**6/6**, with verified Unity source paths and canonical Windows PIO/compiler.
The full canonical native run passed **1204 cases / 127 suite runs / 10
invocations**. The final two manager log-level changes were then regression-tested
against its entire **61/61** suite. Unchanged native checks were reused; all
current production source inputs were frozen before both IDF builds.

The native tests now execute the same probe logging/classification code as
firmware, using test GPIO sampling and injectable I2C probe errors. Required
devices, timeout, stuck bus, detected-device loss, partially initialized DAC
loss, single normal INFO and unchanged retry bounds are exercised.

Both ESP-IDF 6.1 profiles passed: `4_3`, `7_dual_i2c`. All **10/10** post-build
artifact sizes/SHA256/identity records passed the existing stamp reader. EEZ
postprocess `--check` passed, source UI has no diff, and source/test diff checks pass.
Both linked app BINs contain the new INFO formats and real-fault diagnostic
formats; the former optional-DAC WARN format is absent. This is a local build
check, not a claim about a loaded device or production firmware.

## Artifacts and evidence

Evidence: `build/optional-module-logs-20261112/`: before source/diff snapshots,
red/green/full-native logs, native manifests referenced by `test-results.json`,
`verification.json`, build logs and `build-results.json`.

Previous exact images/debug/manifests (62 files) were saved before building in
`before-build-artifacts.zip` and independently read back/checked by SHA256.
Published `2dcd878` artifacts were not replaced.

These app BINs were built before the local code commit from `f0c13dea` plus
the recorded dirty source. They must retain their generated dirty identities;
do not relabel them as a clean build of the later source commit. A future release
requires its own artifact/authorization checks. No devices, COM ports, pushes,
signing, publication, production or remote refs were changed.

- `4_3`: `f0c13de-dirty`, 3401392 bytes, SHA256 `894ae12955a8e0d0379128970a86049b16b1aee61220cf58b88cd9436c705e2a`.
- `7_dual_i2c`: `f0c13de-7-dual-i2c-dirty`, 3403472 bytes, SHA256 `216cfe4bab981ef77054289028e5eafcaa596da1112a891a117cde85d40fbd5b`.
