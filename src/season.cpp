/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "season.h"

namespace Snow
{

std::optional<MonthDay> parseMonthDay(QStringView text)
{
    if (text.size() != 5 || text.at(2) != QLatin1Char('-')) {
        return std::nullopt;
    }

    bool monthOk = false;
    bool dayOk = false;
    const int month = text.first(2).toInt(&monthOk);
    const int day = text.sliced(3).toInt(&dayOk);
    if (!monthOk || !dayOk) {
        return std::nullopt;
    }

    // Checked against a leap year, so that Feb 29 is a day of the year: it is
    // in about one year in four, and a season boundary has to be able to name
    // it (see MonthDay for what it means in the other three).
    if (!QDate::isValid(2000, month, day)) {
        return std::nullopt;
    }

    return MonthDay{month, day};
}

QString formatMonthDay(MonthDay monthDay)
{
    return QStringLiteral("%1-%2")
        .arg(monthDay.month, 2, 10, QLatin1Char('0'))
        .arg(monthDay.day, 2, 10, QLatin1Char('0'));
}

bool inSeason(QDate today, MonthDay start, MonthDay end)
{
    const MonthDay day = MonthDay::of(today);

    if (start == end) {
        return true;
    }
    if (start < end) {
        return start <= day && day <= end;
    }
    // Wraps over New Year: from the start to Dec 31, and from Jan 1 to the end.
    return day >= start || day <= end;
}

QDate nextBoundary(QDate today, MonthDay start, MonthDay end)
{
    if (start == end || !today.isValid()) {
        return QDate();
    }

    // Walked a day at a time rather than worked out, because working it out is
    // where the cases are -- a season that wraps, one that does not, a Feb 29
    // boundary in a year without one -- and every one of them is already
    // answered by inSeason(). This runs once a season boundary, not once a
    // frame, and a boundary is never more than a year and a day away.
    const bool now = inSeason(today, start, end);
    for (int days = 1; days <= 367; ++days) {
        const QDate candidate = today.addDays(days);
        if (inSeason(candidate, start, end) != now) {
            return candidate;
        }
    }

    // Unreachable: two distinct boundaries each come round once a year.
    return QDate();
}

} // namespace Snow
