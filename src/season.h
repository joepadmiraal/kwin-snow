/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QDate>
#include <QString>
#include <QStringView>

#include <optional>

namespace Snow
{

/**
 * A day of the year with no year in it: what `seasonStart` and `seasonEnd`
 * hold, written `MM-DD` in kwinrc.
 *
 * Compared as the pair (month, day) and never turned into a QDate of any
 * particular year. That makes Feb 29 behave the same way every year without a
 * special case: in a year that has no Feb 29, Feb 28 is before it and Mar 1
 * after it, so a season *starting* on Feb 29 starts on Mar 1 and one *ending*
 * on it ends with the last day of February.
 */
struct MonthDay {
    int month = 1;
    int day = 1;

    friend constexpr auto operator<=>(const MonthDay &, const MonthDay &) = default;

    /** @a date without its year. */
    static MonthDay of(QDate date)
    {
        return MonthDay{date.month(), date.day()};
    }
};

/**
 * The days it snows on, when the effect is seasonal: `seasonStart` to
 * `seasonEnd`, both included. See inSeason() for what the two can be.
 */
struct Season {
    MonthDay start;
    MonthDay end;
};

/**
 * @a text as a MonthDay, or nothing when it is not a day of the year.
 *
 * Exactly `MM-DD`, both fields two digits. Feb 29 is a day of the year; Feb 30
 * and Apr 31 are not. Anything else is a hand-edited kwinrc, and the caller
 * decides what to fall back to.
 */
std::optional<MonthDay> parseMonthDay(QStringView text);

/** @a monthDay as kwinrc spells it: `MM-DD`. */
QString formatMonthDay(MonthDay monthDay);

/**
 * Whether @a today is in the season that runs from @a start to @a end.
 *
 * Both ends are in season: a season of Nov 15 to Jan 15 snows on both of those
 * days and stops on Jan 16. A @a start later in the year than @a end wraps
 * over New Year, which is the ordinary case rather than the odd one. A @a start
 * equal to @a end is all year: someone who set both to the same day has not
 * asked for no snow at all, which is what switching the effect off is for.
 */
bool inSeason(QDate today, MonthDay start, MonthDay end);

/**
 * The first day after @a today on which inSeason() answers differently from
 * how it answers for @a today: the day the season starts, or the day after it
 * ends. An invalid QDate when there is no such day, which is a season that
 * lasts all year.
 *
 * A day rather than a moment, because the season turns at the user's local
 * midnight; turning it into one is the caller's (SeasonClock).
 */
QDate nextBoundary(QDate today, MonthDay start, MonthDay end);

} // namespace Snow
