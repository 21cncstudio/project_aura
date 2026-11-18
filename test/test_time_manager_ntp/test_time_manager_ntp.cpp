#include <unity.h>
#include <cstdlib>
#include <string>
#include "ui/UiTimeZoneDraft.h"
#include "core/TimeZonePreview.h"

#include "ArduinoMock.h"
#include "SntpMock.h"
#include "TimeMock.h"
#include "core/BootState.h"
#include "modules/StorageManager.h"
#include "modules/TimeManager.h"

void setUp() {
    setMillis(0);
    setNowEpoch(0);
    boot_reset_reason = ESP_RST_POWERON;
    SntpMock::reset();
}

void tearDown() {}

void test_time_manager_ntp_uses_default_public_servers_when_custom_server_is_empty() {
    StorageManager storage;
    storage.begin();

    TimeManager manager;
    manager.begin(storage);

    TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
    TEST_ASSERT_TRUE(SntpMock::wasConfigCalled());
    TEST_ASSERT_TRUE(SntpMock::isEnabled());
    TEST_ASSERT_EQUAL_STRING("pool.ntp.org", SntpMock::lastServer1());
    TEST_ASSERT_EQUAL_STRING("time.nist.gov", SntpMock::lastServer2());
    TEST_ASSERT_EQUAL_STRING("time.google.com", SntpMock::lastServer3());
}

void test_time_manager_ntp_uses_custom_server_when_configured() {
    StorageManager storage;
    storage.begin();
    storage.config().ntp_server = "192.168.1.1";

    TimeManager manager;
    manager.begin(storage);

    TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
    TEST_ASSERT_TRUE(SntpMock::wasConfigCalled());
    TEST_ASSERT_EQUAL_STRING("192.168.1.1", SntpMock::lastServer1());
    TEST_ASSERT_EQUAL_STRING("", SntpMock::lastServer2());
    TEST_ASSERT_EQUAL_STRING("", SntpMock::lastServer3());
}

void test_time_manager_set_ntp_server_pref_restarts_sync_with_new_server() {
    StorageManager storage;
    storage.begin();

    TimeManager manager;
    manager.begin(storage);
    TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
    TEST_ASSERT_EQUAL_STRING("pool.ntp.org", SntpMock::lastServer1());

    advanceMillis(100);
    TEST_ASSERT_TRUE(manager.setNtpServerPref(" router.local "));
    TEST_ASSERT_EQUAL_STRING("router.local", manager.ntpServerPref().c_str());
    TEST_ASSERT_EQUAL_STRING("router.local", SntpMock::lastServer1());
    TEST_ASSERT_EQUAL_STRING("", SntpMock::lastServer2());
    TEST_ASSERT_EQUAL_STRING("", SntpMock::lastServer3());
}

void test_time_manager_prefers_timezone_name_over_legacy_index() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Australia/Sydney";
    storage.config().tz_index = TimeManager::findTimezoneIndex("Europe/London");

    TimeManager manager;
    manager.begin(storage);

    TEST_ASSERT_EQUAL_STRING("Australia/Sydney", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_INT(TimeManager::findTimezoneIndex("Australia/Sydney"),
                          storage.config().tz_index);
    TEST_ASSERT_EQUAL_STRING("Australia/Sydney", storage.config().tz_name.c_str());

    TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
    TEST_ASSERT_EQUAL_STRING("AEST-10AEDT,M10.1.0,M4.1.0/3", SntpMock::lastTimezone());
}

void test_time_manager_migrates_legacy_timezone_index_to_name() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_index = 14;  // Europe/Paris in the pre-Berlin numeric list.

    TimeManager manager;
    manager.begin(storage);

    TEST_ASSERT_EQUAL_STRING("Europe/Paris", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_INT(TimeManager::findTimezoneIndex("Europe/Paris"), storage.config().tz_index);
    TEST_ASSERT_EQUAL_STRING("Europe/Paris", storage.config().tz_name.c_str());
}

void test_time_manager_set_timezone_index_persists_name_and_index() {
    StorageManager storage;
    storage.begin();

    TimeManager manager;
    manager.begin(storage);

    const int new_york_index = TimeManager::findTimezoneIndex("America/New_York");
    TEST_ASSERT_TRUE(manager.setTimezoneIndex(new_york_index));
    TEST_ASSERT_EQUAL_STRING("America/New_York", storage.config().tz_name.c_str());
    TEST_ASSERT_EQUAL_INT(new_york_index, storage.config().tz_index);
}

void test_time_manager_supports_brisbane_without_dst() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Australia/Brisbane";

    TimeManager manager;
    manager.begin(storage);

    TEST_ASSERT_EQUAL_STRING("Australia/Brisbane", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_INT(10 * 60, manager.getTimezone().offset_min);
    TEST_ASSERT_EQUAL_STRING("Australia/Brisbane", storage.config().tz_name.c_str());

    TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
    TEST_ASSERT_EQUAL_STRING("AEST-10", SntpMock::lastTimezone());
}

void test_time_manager_supports_berlin_with_dst_rules() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/Berlin";

    TimeManager manager;
    manager.begin(storage);

    TEST_ASSERT_EQUAL_STRING("Europe/Berlin", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_INT(60, manager.getTimezone().offset_min);
    TEST_ASSERT_EQUAL_STRING("Europe/Berlin", storage.config().tz_name.c_str());

    TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
    TEST_ASSERT_EQUAL_STRING("CET-1CEST,M3.5.0,M10.5.0/3", SntpMock::lastTimezone());
}

void test_time_manager_berlin_reports_current_dst_offset() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/Berlin";

    TimeManager manager;
    manager.begin(storage);

    setNowEpoch(1768478400);  // 2026-01-15 12:00:00 UTC
    TEST_ASSERT_EQUAL_INT(60, manager.currentUtcOffsetMinutes());

    setNowEpoch(1777377600);  // 2026-04-28 12:00:00 UTC
    TEST_ASSERT_EQUAL_INT(120, manager.currentUtcOffsetMinutes());
}

void test_time_manager_supports_atlantic_timezones_and_persists_selection() {
    struct ZoneCase {
        const char *name;
        const char *posix;
    };
    const ZoneCase cases[] = {
        { "America/Halifax", "AST4ADT,M3.2.0,M11.1.0" },
        { "America/Moncton", "AST4ADT,M3.2.0,M11.1.0" },
        { "America/Puerto_Rico", "AST4" },
    };
    for (const auto &zone : cases) {
        StorageManager storage;
        storage.begin();
        TimeManager manager;
        manager.begin(storage);
        const int index = TimeManager::findTimezoneIndex(zone.name);
        TEST_ASSERT_TRUE(manager.setTimezoneIndex(index));
        TEST_ASSERT_EQUAL_STRING(zone.name, manager.getTimezone().name);
        TEST_ASSERT_EQUAL_INT(-240, manager.getTimezone().offset_min);
        TEST_ASSERT_EQUAL_STRING(zone.name, storage.config().tz_name.c_str());
        TEST_ASSERT_EQUAL_INT(index, storage.config().tz_index);
        TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
        TEST_ASSERT_EQUAL_STRING(zone.posix, SntpMock::lastTimezone());

        // Named settings remain authoritative even if an older list stored
        // a different numeric position for the selected zone.
        storage.config().tz_index = 0;
        TimeManager reloaded;
        reloaded.begin(storage);
        TEST_ASSERT_EQUAL_STRING(zone.name, reloaded.getTimezone().name);
        TEST_ASSERT_EQUAL_INT(index, storage.config().tz_index);
    }
}

void test_time_manager_atlantic_canada_switches_at_local_two_am() {
    struct ClockCase {
        time_t utc;
        int year, month, day, hour, minute, second, dst;
    };
    const ClockCase cases[] = {
        { 1768478400, 2026, 1, 15, 8, 0, 0, 0 }, // Winter UTC-4.
        { 1772949599, 2026, 3, 8, 1, 59, 59, 0 },
        { 1772949600, 2026, 3, 8, 3, 0, 0, 1 },  // Spring skips 02:00.
        { 1784116800, 2026, 7, 15, 9, 0, 0, 1 }, // Summer UTC-3.
        { 1793509199, 2026, 11, 1, 1, 59, 59, 1 },
        { 1793509200, 2026, 11, 1, 1, 0, 0, 0 }, // Autumn repeats 01:00.
        { 1805003999, 2027, 3, 14, 1, 59, 59, 0 },
        { 1805004000, 2027, 3, 14, 3, 0, 0, 1 },
        { 1825563599, 2027, 11, 7, 1, 59, 59, 1 },
        { 1825563600, 2027, 11, 7, 1, 0, 0, 0 },
    };
    for (const char *name : { "America/Halifax", "America/Moncton" }) {
        StorageManager storage;
        storage.begin();
        storage.config().tz_name = name;
        TimeManager manager;
        manager.begin(storage);
        TEST_ASSERT_EQUAL_STRING(name, manager.getTimezone().name);
        for (const auto &sample : cases) {
            setNowEpoch(sample.utc);
            tm local = {};
            TEST_ASSERT_TRUE(manager.getLocalTime(local));
            TEST_ASSERT_EQUAL_INT(sample.year, local.tm_year + 1900);
            TEST_ASSERT_EQUAL_INT(sample.month, local.tm_mon + 1);
            TEST_ASSERT_EQUAL_INT(sample.day, local.tm_mday);
            TEST_ASSERT_EQUAL_INT(sample.hour, local.tm_hour);
            TEST_ASSERT_EQUAL_INT(sample.minute, local.tm_min);
            TEST_ASSERT_EQUAL_INT(sample.second, local.tm_sec);
            TEST_ASSERT_EQUAL_INT(sample.dst, local.tm_isdst);
            TEST_ASSERT_EQUAL_INT(sample.dst ? -180 : -240,
                                  manager.currentUtcOffsetMinutes());
        }
    }
}

void test_time_manager_puerto_rico_stays_at_utc_minus_four() {
    struct ClockCase {
        time_t utc;
        int hour, minute, second;
    };
    const ClockCase cases[] = {
        { 1768478400, 8, 0, 0 },
        { 1772949599, 1, 59, 59 },
        { 1772949600, 2, 0, 0 },
        { 1784116800, 8, 0, 0 },
        { 1793509199, 0, 59, 59 },
        { 1793509200, 1, 0, 0 },
    };
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "America/Puerto_Rico";
    TimeManager manager;
    manager.begin(storage);
    TEST_ASSERT_EQUAL_STRING("America/Puerto_Rico", manager.getTimezone().name);
    for (const auto &sample : cases) {
        setNowEpoch(sample.utc);
        tm local = {};
        TEST_ASSERT_TRUE(manager.getLocalTime(local));
        TEST_ASSERT_EQUAL_INT(sample.hour, local.tm_hour);
        TEST_ASSERT_EQUAL_INT(sample.minute, local.tm_min);
        TEST_ASSERT_EQUAL_INT(sample.second, local.tm_sec);
        TEST_ASSERT_EQUAL_INT(0, local.tm_isdst);
        TEST_ASSERT_EQUAL_INT(-240, manager.currentUtcOffsetMinutes());
    }
}

void test_time_manager_preserves_named_zones_with_stale_numeric_indices() {
    for (size_t i = 0; i < TIME_ZONE_COUNT; ++i) {
        StorageManager storage;
        storage.begin();
        storage.config().tz_name = kTimeZones[i].name;
        storage.config().tz_index = 0;
        TimeManager manager;
        manager.begin(storage);
        TEST_ASSERT_EQUAL_STRING(kTimeZones[i].name, manager.getTimezone().name);
        TEST_ASSERT_EQUAL_INT(i, storage.config().tz_index);
    }
}

void test_time_manager_existing_eastern_zone_reports_offset_at_dst_boundaries() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "America/New_York";
    TimeManager manager;
    manager.begin(storage);
    const struct {
        time_t utc;
        int offset;
    } cases[] = {
        { 1772953199, -300 }, // 2026-03-08 06:59:59 UTC.
        { 1772953200, -240 },
        { 1793512799, -240 }, // 2026-11-01 05:59:59 UTC.
        { 1793512800, -300 },
    };
    for (const auto &sample : cases) {
        setNowEpoch(sample.utc);
        TEST_ASSERT_EQUAL_INT(sample.offset, manager.currentUtcOffsetMinutes());
    }
}

void test_time_manager_utc_offset_handles_date_rollovers_and_fractional_zones() {
    const struct {
        const char *name;
        time_t utc;
        int offset;
    } cases[] = {
        { "Pacific/Kiritimati", 1767182400, 840 }, // Local 2026, UTC still 2025.
        { "Etc/GMT+12", 1767227400, -720 },        // Local 2025, UTC already 2026.
        { "Asia/Kathmandu", 1767227400, 345 },
        { "Asia/Kolkata", 1767227400, 330 },
    };
    for (const auto &sample : cases) {
        StorageManager storage;
        storage.begin();
        storage.config().tz_name = sample.name;
        TimeManager manager;
        manager.begin(storage);
        setNowEpoch(sample.utc);
        TEST_ASSERT_EQUAL_INT(sample.offset, manager.currentUtcOffsetMinutes());
    }
}

void test_time_manager_preserves_legacy_numeric_zones_after_list_expansion() {
    const char *legacy_names[] = {
        "Etc/GMT+12", "Pacific/Midway", "Pacific/Honolulu", "America/Anchorage",
        "America/Los_Angeles", "America/Denver", "America/Chicago", "America/New_York",
        "America/Santiago", "America/St_Johns", "America/Sao_Paulo", "Atlantic/South_Georgia",
        "Atlantic/Azores", "Europe/London", "Europe/Paris", "Europe/Kiev",
        "Africa/Cairo", "Europe/Moscow", "Asia/Tehran", "Asia/Dubai",
        "Asia/Kabul", "Asia/Karachi", "Asia/Kolkata", "Asia/Kathmandu",
        "Asia/Dhaka", "Asia/Yangon", "Asia/Bangkok", "Asia/Shanghai",
        "Asia/Singapore", "Asia/Tokyo", "Australia/Adelaide", "Australia/Brisbane",
        "Australia/Sydney", "Pacific/Noumea", "Pacific/Auckland", "Pacific/Chatham",
        "Pacific/Tongatapu", "Pacific/Kiritimati",
    };
    for (size_t i = 0; i < sizeof(legacy_names) / sizeof(legacy_names[0]); ++i) {
        StorageManager storage;
        storage.begin();
        storage.config().tz_name = "";
        storage.config().tz_index = static_cast<int>(i);
        TimeManager manager;
        manager.begin(storage);
        TEST_ASSERT_EQUAL_STRING(legacy_names[i], manager.getTimezone().name);
        TEST_ASSERT_EQUAL_STRING(legacy_names[i], storage.config().tz_name.c_str());
        TEST_ASSERT_EQUAL_INT(TimeManager::findTimezoneIndex(legacy_names[i]),
                              storage.config().tz_index);
    }
}


void test_timezone_draft_browsing_all_zones_does_not_change_runtime_or_preferences() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    setNowEpoch(1794603600); // 2026-11-13 21:00 UTC, Sydney is already Nov 14.
    const int active = manager.getTimezoneIndex();
    const std::string active_posix = getenv("TZ") ? getenv("TZ") : "";
    UiTimeZoneDraft draft;
    draft.begin(manager);
    bool preview_crossed_midnight = false;
    for (size_t i = 0; i < TIME_ZONE_COUNT * 2; ++i) {
        draft.adjust(manager, 1);
        (void)draft.utcOffsetMinutes(manager);
        if (std::string(draft.selection(manager).name) == "Australia/Sydney") {
            preview_crossed_midnight = true;
        }
        TEST_ASSERT_EQUAL_INT(active, manager.getTimezoneIndex());
        TEST_ASSERT_EQUAL_STRING("Europe/London", storage.config().tz_name.c_str());
        TEST_ASSERT_EQUAL_STRING(active_posix.c_str(), getenv("TZ"));
        tm local{};
        TEST_ASSERT_TRUE(manager.getLocalTime(local));
        TEST_ASSERT_EQUAL_INT(13, local.tm_mday);
        TEST_ASSERT_EQUAL_INT(21, local.tm_hour);
        TEST_ASSERT_EQUAL_INT64(1794603600, mockNow());
    }
    TEST_ASSERT_TRUE(preview_crossed_midnight);
    TEST_ASSERT_FALSE(draft.hasChanges(manager));
    TEST_ASSERT_FALSE(draft.apply(manager));
}

void test_timezone_draft_apply_changes_only_the_final_selection_and_keeps_epoch() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    setNowEpoch(1794603600);
    UiTimeZoneDraft draft;
    draft.begin(manager);
    const int destination = TimeManager::findTimezoneIndex("America/Halifax");
    draft.adjust(manager, destination - manager.getTimezoneIndex());
    TEST_ASSERT_TRUE(draft.hasChanges(manager));
    TEST_ASSERT_EQUAL_STRING("Europe/London", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_STRING("Europe/London", storage.config().tz_name.c_str());
    TEST_ASSERT_TRUE(draft.apply(manager));
    TEST_ASSERT_FALSE(draft.hasChanges(manager));
    TEST_ASSERT_EQUAL_STRING("America/Halifax", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_STRING("America/Halifax", storage.config().tz_name.c_str());
    TEST_ASSERT_EQUAL_INT(destination, storage.config().tz_index);
    TEST_ASSERT_EQUAL_INT(-240, manager.currentUtcOffsetMinutes());
    TEST_ASSERT_EQUAL_INT64(1794603600, mockNow());
    tm local{};
    TEST_ASSERT_TRUE(manager.getLocalTime(local));
    TEST_ASSERT_EQUAL_INT(17, local.tm_hour);
    TEST_ASSERT_FALSE(draft.apply(manager)); // A second Save does not reapply.
}

void test_timezone_draft_reopening_discards_unsaved_selection() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    UiTimeZoneDraft draft;
    draft.begin(manager);
    draft.adjust(manager, 1);
    TEST_ASSERT_TRUE(draft.hasChanges(manager));
    draft.begin(manager);
    TEST_ASSERT_FALSE(draft.hasChanges(manager));
    TEST_ASSERT_EQUAL_STRING("Europe/London", draft.selection(manager).name);
    TEST_ASSERT_EQUAL_STRING("Europe/London", storage.config().tz_name.c_str());
}

void test_timezone_draft_wraps_both_directions_without_mutating_active_zone() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = kTimeZones[0].name;
    TimeManager manager;
    manager.begin(storage);
    UiTimeZoneDraft draft;
    draft.begin(manager);
    draft.adjust(manager, -1);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(TIME_ZONE_COUNT)-1, draft.index(manager));
    TEST_ASSERT_EQUAL_INT(0, manager.getTimezoneIndex());
    draft.adjust(manager, 1);
    TEST_ASSERT_FALSE(draft.hasChanges(manager));
    draft.adjust(manager, static_cast<int>(TIME_ZONE_COUNT)*3+2);
    TEST_ASSERT_EQUAL_INT(2, draft.index(manager));
    TEST_ASSERT_EQUAL_INT(0, manager.getTimezoneIndex());
}

void test_timezone_draft_save_uses_current_dst_offset_for_selected_zone() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    setNowEpoch(1777377600); // April, Atlantic Canada is on daylight time.
    UiTimeZoneDraft draft;
    draft.begin(manager);
    draft.adjust(manager, TimeManager::findTimezoneIndex("America/Moncton")-manager.getTimezoneIndex());
    TEST_ASSERT_TRUE(draft.apply(manager));
    TEST_ASSERT_EQUAL_INT(-180, manager.currentUtcOffsetMinutes());
    TEST_ASSERT_EQUAL_INT64(1777377600, mockNow());
}

void test_timezone_draft_unsaved_selection_is_not_loaded_by_a_new_manager() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    UiTimeZoneDraft draft;
    draft.begin(manager);
    draft.adjust(manager, TimeManager::findTimezoneIndex("Australia/Sydney")-manager.getTimezoneIndex());
    TimeManager after_reopen;
    after_reopen.begin(storage);
    TEST_ASSERT_EQUAL_STRING("Europe/London", after_reopen.getTimezone().name);
}

void test_timezone_preview_all_catalog_offsets_without_applying_or_saving() {
    const int winter[] = { -720,-660,-600,-540,-480,-420,-360,-300,-240,-240,-240,-180,-210,-180,-120,-60,0,60,60,120,120,180,210,240,270,300,330,345,360,390,420,480,480,540,630,600,660,660,780,825,780,840 };
    const int summer[] = { -720,-660,-600,-480,-420,-360,-300,-240,-180,-180,-240,-240,-150,-180,-120,0,60,120,120,180,180,180,210,240,270,300,330,345,360,390,420,480,480,540,570,600,600,660,720,765,780,840 };
    TEST_ASSERT_EQUAL_UINT(TIME_ZONE_COUNT, sizeof(winter) / sizeof(winter[0]));
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    const int active = manager.getTimezoneIndex();
    const int saved_index = storage.config().tz_index;
    const std::string active_posix = getenv("TZ");
    for (int season = 0; season < 2; ++season) {
        const time_t epoch = season ? 1784116800 : 1768478400;
        setNowEpoch(epoch); // 2026 July/January 15, 12:00 UTC.
        for (size_t i = 0; i < TIME_ZONE_COUNT; ++i) {
            TEST_ASSERT_EQUAL_INT(season ? summer[i] : winter[i],
                                  manager.previewUtcOffsetMinutes(static_cast<int>(i)));
            TEST_ASSERT_EQUAL_INT(active, manager.getTimezoneIndex());
            TEST_ASSERT_EQUAL_INT(saved_index, storage.config().tz_index);
            TEST_ASSERT_EQUAL_STRING("Europe/London", storage.config().tz_name.c_str());
            TEST_ASSERT_EQUAL_STRING(active_posix.c_str(), getenv("TZ"));
            TEST_ASSERT_EQUAL_INT64(epoch, mockNow());
        }
    }
}

void test_timezone_preview_changes_at_exact_dst_boundary_without_applying() {
    const struct { const char *zone; time_t transition; int before; int after; } cases[] = {
        { "America/Halifax", 1772949600, -240, -180 },
        { "America/Halifax", 1793509200, -180, -240 },
        { "America/New_York", 1772953200, -300, -240 },
        { "Europe/London", 1774746000, 0, 60 },
        { "Europe/London", 1792890000, 60, 0 },
        { "Australia/Adelaide", 1775320200, 630, 570 },
        { "Pacific/Chatham", 1790431200, 765, 825 },
        { "Africa/Cairo", 1793307600, 180, 120 },
        { "America/Santiago", 1788667200, -240, -180 },
    };
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    const int active = manager.getTimezoneIndex();
    const std::string active_posix = getenv("TZ");
    for (const auto &sample : cases) {
        const int index = TimeManager::findTimezoneIndex(sample.zone);
        setNowEpoch(sample.transition - 1);
        TEST_ASSERT_EQUAL_INT(sample.before, manager.previewUtcOffsetMinutes(index));
        setNowEpoch(sample.transition);
        TEST_ASSERT_EQUAL_INT(sample.after, manager.previewUtcOffsetMinutes(index));
        TEST_ASSERT_EQUAL_INT(active, manager.getTimezoneIndex());
        TEST_ASSERT_EQUAL_STRING(active_posix.c_str(), getenv("TZ"));
    }
}

void test_timezone_draft_formats_selected_offset_before_save() {
    const struct { const char *zone; const char *display; } cases[] = {
        { "America/Halifax", "-04:00" },
        { "America/Moncton", "-04:00" },
        { "America/Puerto_Rico", "-04:00" },
        { "Australia/Sydney", "+11:00" },
        { "Australia/Adelaide", "+10:30" },
        { "Pacific/Chatham", "+13:45" },
        { "Asia/Kathmandu", "+05:45" },
    };
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    setNowEpoch(1794657600); // 2026-11-14 12:00 UTC.
    const int active = manager.getTimezoneIndex();
    const std::string active_posix = getenv("TZ");
    UiTimeZoneDraft draft;
    draft.begin(manager);
    for (const auto &sample : cases) {
        draft.adjust(manager, TimeManager::findTimezoneIndex(sample.zone) - draft.index(manager));
        char display[12] = {};
        TimeManager::formatTzOffset(draft.utcOffsetMinutes(manager), display, sizeof(display));
        TEST_ASSERT_EQUAL_STRING(sample.display, display);
        TEST_ASSERT_EQUAL_INT(active, manager.getTimezoneIndex());
        TEST_ASSERT_EQUAL_STRING("Europe/London", storage.config().tz_name.c_str());
        TEST_ASSERT_EQUAL_STRING(active_posix.c_str(), getenv("TZ"));
        tm local = {};
        TEST_ASSERT_TRUE(manager.getLocalTime(local));
        TEST_ASSERT_EQUAL_INT(14, local.tm_mday);
        TEST_ASSERT_EQUAL_INT(12, local.tm_hour);
    }
}

void test_timezone_preview_clock_unset_and_invalid_rules_have_safe_fallback() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    setNowEpoch(0);
    TEST_ASSERT_EQUAL_INT(600, manager.previewUtcOffsetMinutes(TimeManager::findTimezoneIndex("Australia/Sydney")));
    TEST_ASSERT_EQUAL_INT(-720, manager.previewUtcOffsetMinutes(-1));
    const char *bad[] = { "", "GMT", "A0", "GMT999999999999999", "GMT0BST,M13.1.0,M10.1.0", "GMT0BST,M3.1.0/2:99,M10.1.0", "GMT0BST,M3.1.0" };
    for (const char *rule : bad) TEST_ASSERT_EQUAL_INT(345, TimeZonePreview::offsetMinutes(rule, 345, 1794657600));
    TEST_ASSERT_EQUAL_INT(345, TimeZonePreview::offsetMinutes(nullptr, 345, 1794657600));
}

void test_timezone_catalog_rules_reach_system_and_ntp_without_truncation() {
    for (size_t i = 0; i < TIME_ZONE_COUNT; ++i) {
        if (!kTimeZones[i].posix) continue;
        StorageManager storage;
        storage.begin();
        storage.config().tz_name = kTimeZones[i].name;
        TimeManager manager;
        manager.begin(storage);
        TEST_ASSERT_EQUAL_STRING(kTimeZones[i].posix, getenv("TZ"));
        TEST_ASSERT_TRUE(manager.updateWifiState(true, true));
        TEST_ASSERT_EQUAL_STRING(kTimeZones[i].posix, SntpMock::lastTimezone());
    }
}

void test_form_zone_only_preserves_unset_and_valid_clocks() {
    for (time_t epoch : {time_t(0), time_t(1794603647)}) {
        StorageManager storage;
        storage.begin();
        storage.config().tz_name = "Europe/London";
        TimeManager manager;
        manager.begin(storage);
        setNowEpoch(epoch);
        UiTimeZoneDraft form;
        form.begin(manager);
        form.adjust(manager, TimeManager::findTimezoneIndex("America/New_York") - manager.getTimezoneIndex());
        TEST_ASSERT_TRUE(form.save(manager, false, 2026, 1, 1, 0, 0));
        TEST_ASSERT_EQUAL_INT64(epoch, mockNow());
        TEST_ASSERT_FALSE(manager.isSystemTimeTrusted());
        TEST_ASSERT_EQUAL_STRING("America/New_York", storage.config().tz_name.c_str());
    }
}

void test_form_manual_edit_rejects_dst_gap_before_committing_zone_and_clock() {
    StorageManager storage;
    storage.begin();
    storage.config().tz_name = "Europe/London";
    TimeManager manager;
    manager.begin(storage);
    setNowEpoch(1794603647);
    UiTimeZoneDraft form;
    form.begin(manager);
    form.adjust(manager, TimeManager::findTimezoneIndex("America/New_York") - manager.getTimezoneIndex());
    TEST_ASSERT_FALSE(form.save(manager, true, 2026, 3, 8, 2, 30));
    TEST_ASSERT_EQUAL_INT64(1794603647, mockNow());
    TEST_ASSERT_FALSE(manager.isSystemTimeTrusted());
    TEST_ASSERT_TRUE(form.hasChanges(manager));
    TEST_ASSERT_EQUAL_STRING("Europe/London", manager.getTimezone().name);
    TEST_ASSERT_EQUAL_STRING("Europe/London", storage.config().tz_name.c_str());
    TEST_ASSERT_TRUE(form.save(manager, true, 2026, 3, 8, 3, 30));
    TEST_ASSERT_EQUAL_INT64(1772955000, mockNow());
    TEST_ASSERT_TRUE(manager.isSystemTimeTrusted());
    TEST_ASSERT_FALSE(form.hasChanges(manager));
    TEST_ASSERT_EQUAL_STRING("America/New_York", storage.config().tz_name.c_str());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_form_zone_only_preserves_unset_and_valid_clocks);
    RUN_TEST(test_form_manual_edit_rejects_dst_gap_before_committing_zone_and_clock);
    RUN_TEST(test_timezone_catalog_rules_reach_system_and_ntp_without_truncation);
    RUN_TEST(test_timezone_preview_all_catalog_offsets_without_applying_or_saving);
    RUN_TEST(test_timezone_preview_changes_at_exact_dst_boundary_without_applying);
    RUN_TEST(test_timezone_draft_formats_selected_offset_before_save);
    RUN_TEST(test_timezone_preview_clock_unset_and_invalid_rules_have_safe_fallback);

    RUN_TEST(test_time_manager_ntp_uses_default_public_servers_when_custom_server_is_empty);
    RUN_TEST(test_time_manager_ntp_uses_custom_server_when_configured);
    RUN_TEST(test_time_manager_set_ntp_server_pref_restarts_sync_with_new_server);
    RUN_TEST(test_time_manager_prefers_timezone_name_over_legacy_index);
    RUN_TEST(test_time_manager_migrates_legacy_timezone_index_to_name);
    RUN_TEST(test_time_manager_set_timezone_index_persists_name_and_index);
    RUN_TEST(test_time_manager_supports_brisbane_without_dst);
    RUN_TEST(test_time_manager_supports_berlin_with_dst_rules);
    RUN_TEST(test_time_manager_berlin_reports_current_dst_offset);
    RUN_TEST(test_time_manager_supports_atlantic_timezones_and_persists_selection);
    RUN_TEST(test_time_manager_atlantic_canada_switches_at_local_two_am);
    RUN_TEST(test_time_manager_puerto_rico_stays_at_utc_minus_four);
    RUN_TEST(test_time_manager_preserves_named_zones_with_stale_numeric_indices);
    RUN_TEST(test_time_manager_existing_eastern_zone_reports_offset_at_dst_boundaries);
    RUN_TEST(test_time_manager_utc_offset_handles_date_rollovers_and_fractional_zones);
    RUN_TEST(test_time_manager_preserves_legacy_numeric_zones_after_list_expansion);
    RUN_TEST(test_timezone_draft_browsing_all_zones_does_not_change_runtime_or_preferences);
    RUN_TEST(test_timezone_draft_apply_changes_only_the_final_selection_and_keeps_epoch);
    RUN_TEST(test_timezone_draft_reopening_discards_unsaved_selection);
    RUN_TEST(test_timezone_draft_wraps_both_directions_without_mutating_active_zone);
    RUN_TEST(test_timezone_draft_save_uses_current_dst_offset_for_selected_zone);
    RUN_TEST(test_timezone_draft_unsaved_selection_is_not_loaded_by_a_new_manager);
    return UNITY_END();
}
