/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QDateEdit>
#include <QString>

namespace Snow
{

/**
 * A date picker with no year in it, bound to an `MM-DD` key.
 *
 * KConfigDialogManager binds a widget through its USER property, and a plain
 * QDateEdit's is a QDate -- which would be written to kwinrc as a whole ISO
 * date, year and all. This one's is the `MM-DD` string the schema declares,
 * and the QDate underneath is only the editor.
 *
 * Every date it holds is in 2000, which is never shown: a leap year, so Feb 29
 * can be picked, and one fixed year, so stepping the month never moves a year
 * nobody can see. No calendar popup, because a calendar shows a year.
 */
class MonthDayEdit : public QDateEdit
{
    Q_OBJECT
    Q_PROPERTY(QString monthDay READ monthDay WRITE setMonthDay NOTIFY monthDayChanged USER true)

public:
    explicit MonthDayEdit(QWidget *parent = nullptr);

    /** The day held, as `MM-DD`. */
    QString monthDay() const;

    /** Hold @a monthDay; text that is not `MM-DD` is ignored. */
    void setMonthDay(const QString &monthDay);

Q_SIGNALS:
    void monthDayChanged(const QString &monthDay);
};

} // namespace Snow
