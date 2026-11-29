/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "monthdayedit.h"

#include "season.h"

#include <KLocalizedString>

namespace Snow
{

// A leap year, so that Feb 29 is in range.
static constexpr int s_year = 2000;

MonthDayEdit::MonthDayEdit(QWidget *parent)
    : QDateEdit(parent)
{
    setDateRange(QDate(s_year, 1, 1), QDate(s_year, 12, 31));
    setCalendarPopup(false);
    // A translatable format rather than the locale's long date format, which
    // has a year in it and, in most locales, a weekday -- and Nov 15 is not a
    // Tuesday in any year anybody is thinking of.
    setDisplayFormat(i18nc("Format of a day of the year with no year in it, as QDate::toString() takes it",
                           "d MMMM"));

    // Belt and braces with USER above: this is the property
    // KConfigDialogManager reads first, ahead of any it would work out.
    setProperty("kcfg_property", QByteArray("monthDay"));

    connect(this, &QDateEdit::dateChanged, this, [this] {
        Q_EMIT monthDayChanged(monthDay());
    });
}

QString MonthDayEdit::monthDay() const
{
    return formatMonthDay(MonthDay::of(date()));
}

void MonthDayEdit::setMonthDay(const QString &monthDay)
{
    if (const std::optional<MonthDay> parsed = parseMonthDay(monthDay)) {
        setDate(QDate(s_year, parsed->month, parsed->day));
    }
}

} // namespace Snow
