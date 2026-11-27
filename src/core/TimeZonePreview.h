// SPDX-FileCopyrightText: 2025-2026 Volodymyr Papush (21CNCStudio)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stdint.h>
#include <time.h>

// Pure preview of the existing catalog's POSIX rules. Never changes process TZ.
// Supports fixed offsets and explicit M.month.week.weekday[/time] DST rules.
namespace TimeZonePreview {
namespace Detail {

inline bool number(const char *&p, int maximum, int &out) {
    if (*p < '0' || *p > '9') return false;
    out = 0;
    do {
        const int digit = *p++ - '0';
        if (out > (maximum - digit) / 10 || digit > maximum) return false;
        out = out * 10 + digit;
    } while (*p >= '0' && *p <= '9');
    return out <= maximum;
}

inline bool name(const char *&p) {
    const char *start = p;
    if (*p == '<') {
        ++p;
        start = p;
        while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
               (*p >= '0' && *p <= '9') || *p == '+' || *p == '-') ++p;
        if (p - start < 3 || *p != '>') return false;
        ++p;
        return true;
    }
    while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) ++p;
    return p - start >= 3;
}

inline bool hms(const char *&p, int max_hour, int &seconds) {
    int sign = 1;
    if (*p == '-' || *p == '+') sign = *p++ == '-' ? -1 : 1;
    int hour = 0, minute = 0, second = 0;
    if (!number(p, max_hour, hour)) return false;
    if (*p == ':') {
        ++p;
        if (!number(p, 59, minute)) return false;
        if (*p == ':') {
            ++p;
            if (!number(p, 59, second)) return false;
        }
    }
    seconds = sign * (hour * 3600 + minute * 60 + second);
    return true;
}

struct Rule {
    int month = 0, week = 0, weekday = 0, seconds = 7200;
};

inline bool rule(const char *&p, Rule &r) {
    if (*p++ != 'M' || !number(p, 12, r.month) || r.month == 0 || *p++ != '.' ||
        !number(p, 5, r.week) || r.week == 0 || *p++ != '.' ||
        !number(p, 6, r.weekday)) return false;
    if (*p == '/') {
        ++p;
        if (!hms(p, 167, r.seconds)) return false;
    }
    return true;
}

inline int monthDays(int year, int month) {
    const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return days[month - 1] + (month == 2 && year % 4 == 0 &&
                             (year % 100 != 0 || year % 400 == 0));
}

inline int64_t civilDays(int year, unsigned month, unsigned day) {
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned y = static_cast<unsigned>(year - era * 400);
    const unsigned m = month > 2 ? month - 3 : month + 9;
    const unsigned d = (153 * m + 2) / 5 + day - 1;
    return static_cast<int64_t>(era) * 146097 + y * 365 + y / 4 - y / 100 + d - 719468;
}

inline int64_t transition(int year, const Rule &r, int offset_before_seconds) {
    const int first_weekday = static_cast<int>((civilDays(year, r.month, 1) + 4) % 7 + 7) % 7;
    int day = 1 + (r.weekday - first_weekday + 7) % 7 + (r.week - 1) * 7;
    if (day > monthDays(year, r.month)) day -= 7; // week 5 means last occurrence.
    return civilDays(year, r.month, day) * 86400 + r.seconds - offset_before_seconds;
}

} // namespace Detail

inline int offsetMinutes(const char *posix, int fallback_minutes, time_t epoch) {
    if (!posix || !*posix) return fallback_minutes;
    const char *p = posix;
    int std_west = 0;
    if (!Detail::name(p) || !Detail::hms(p, 24, std_west) || std_west % 60) return fallback_minutes;
    if (!*p) return -std_west / 60;
    if (!Detail::name(p)) return fallback_minutes;
    int dst_west = std_west - 3600;
    if (*p != ',' && !Detail::hms(p, 24, dst_west)) return fallback_minutes;
    Detail::Rule start, end;
    if (dst_west % 60 || *p++ != ',' || !Detail::rule(p, start) ||
        *p++ != ',' || !Detail::rule(p, end) || *p) return fallback_minutes;
    tm utc = {};
#ifdef _WIN32
    if (gmtime_s(&utc, &epoch) != 0) return fallback_minutes;
#else
    if (!gmtime_r(&epoch, &utc)) return fallback_minutes;
#endif
    const int year = utc.tm_year + 1900;
    if (year < 1900 || year > 9998) return fallback_minutes;
    // Transition times are wall time before the change: standard at start,
    // daylight at end. Consider adjacent years for /24 and UTC-year rollover.
    int64_t latest = INT64_MIN;
    bool daylight = false;
    for (int y = year - 1; y <= year + 1; ++y) {
        const int64_t a = Detail::transition(y, start, -std_west);
        const int64_t b = Detail::transition(y, end, -dst_west);
        if (a <= static_cast<int64_t>(epoch) && a > latest) { latest = a; daylight = true; }
        if (b <= static_cast<int64_t>(epoch) && b > latest) { latest = b; daylight = false; }
    }
    return -(daylight ? dst_west : std_west) / 60;
}

} // namespace TimeZonePreview
