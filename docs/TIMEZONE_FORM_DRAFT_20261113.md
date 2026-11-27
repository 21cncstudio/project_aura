# Time-zone form browsing — 13 November 2026

Owner reproduced DailyHistory backward-date/reset warnings and two 500ms LVGL mutex acquisition failures on 4.3-inch while merely browsing zones, without pressing Save. Source inspection confirmed that both arrow handlers called TimeManager::adjustTimezone immediately. That applied process-wide TZ, persisted the entire configuration synchronously and ran auto-night work inside the LVGL callback on every click. The history module therefore observed intermediate local dates (20261113 -> 20261114 -> 20261113). The history and heartbeat paths are unchanged from published beta 2dcd878. Timing correlation identifies synchronous persistence as a plausible contributor to contention, not a measurement of a particular slow flash operation.

## Fix

UiTimeZoneDraft holds only the clock form selection. Arrow handlers change the draft and mark the form dirty. The existing Save/Back button now reflects a pending timezone; Save applies exactly the final selection through the existing TimeManager persistence path. Opening the form again resets an uncommitted selection from the active configuration. Manual date/time edits retain their existing behavior; a timezone-only save keeps the UTC instant and resynchronizes form fields from the newly displayed local time rather than setting the old zone's clock fields as a new time.

While a different zone is pending, the UTC-offset field shows `--`. Its correct current UTC/DST offset appears after Save. This avoids showing the active zone's offset beside an unapplied name or temporarily changing global TZ to calculate a preview. No timezone/DST implementation, library, EEZ layout, RTC/NTP driver, history guard, persisted history format, SD/CSV cleanup policy or dependency was changed. Deliberately saving a zone that changes the calendar day still uses existing history day-transition policy; the fix specifically prevents unconfirmed browsing from changing it.

The one explicit Save still uses the established durable persistence path. This patch removes repeated persistence from browsing, not every possible blocking settings operation. Measure the actual Save on hardware and do not suppress genuine LVGL warnings.

## Validation

- 104/104 canonical native cases across TimeManager (42), NTP/timezones (22) and DailyExtremaHistory (40).
- Six new draft cases check full list/wrap/reopen, unchanged real process TZ/UTC/preferences during browsing, final-only commit and current DST offset.
- Two integration cases drive real daily accumulation during two full zone cycles across a different local date, with SD ready and absent. All original extrema/sample counts and current CSV are retained, with no pending-day drop or prune.
- Negative control reinserting the former immediate TimeManager adjustment is rejected by concrete assertions. The header is restored byte-for-byte, then the final 104 cases pass again.
- EEZ postprocess --check passes. No generated EEZ files were rebuilt.

Evidence: `build/timezone-preview-20261113/`: source-before, before-sha256.json, before-status.txt, native-timezone.log, native-targeted.log, negative-control-immediate-apply.log, native-final.log. Final native manifest: `.pio/native-tests/reports/` (see native-final.log). Hardware warning/CSV evidence is retained on the Mac under `/var/tmp/aura-release-1.2.1-20261115/` and in the release staging handoff.

## Hardware and release boundary

The owner authorized repeated local flashes/tests and using the debug-connected Pixel 3 camera. Current boards still run the earlier stable candidate 312b77c; both fresh full backups/readbacks and signed packages are retained under `D:/21cncstudio/project_aura_aq/release-staging/1.2.1-20261115/`. Those results do not qualify this new fix. The owner confirmed display/touch, but explicitly clarified full power disconnection has not yet occurred. A camera shows Hub and Aura 7; it does not itself provide physical touch.

Next: commit the exact tested fix, include it in the isolated clean 1.2.1 candidate, rebuild both profiles with the preserved SDK/config/component pins, make new full snapshots and install app-only, verify exact runtime identity and camera/UI interactions, then start a new clearly labelled soak. Cold OFF/ON remains separate. Keep the old large refactor codex/aura-common-refactor-20261112 excluded. No public push or publication before Sunday; the owner approved a local testing exception. Sunday time is still unagreed and its automation remains paused.
