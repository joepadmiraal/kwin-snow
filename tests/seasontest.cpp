/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

/*
    Which days it snows on, checked without a clock.

    The season is two days of the year and a question about a third, so the
    whole of the arithmetic is here: a season that wraps over New Year and one
    that does not, the one that lasts all year, Feb 29 on either side of the
    question, and the boundary days themselves. What turns the answer into a
    timer -- SeasonClock, on the wall clock -- needs the real date and is
    checked in the nested session; see docs/development.md.
*/

#include "season.h"

#include <QTest>

using namespace Snow;

Q_DECLARE_METATYPE(Snow::MonthDay)

static constexpr MonthDay s_nov15{11, 15};
static constexpr MonthDay s_jan15{1, 15};

class SeasonTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesMonthDay_data();
    void parsesMonthDay();
    void formatsWhatItParses();

    void inSeason_data();
    void inSeason();

    void nextBoundary_data();
    void nextBoundary();

    void aSeasonOfOneDayIsAllYear();
    void theBoundaryIsAlwaysWhereTheAnswerChanges();
};

void SeasonTest::parsesMonthDay_data()
{
    QTest::addColumn<QString>("text");
    QTest::addColumn<bool>("valid");
    QTest::addColumn<MonthDay>("expected");

    QTest::newRow("the default start") << QStringLiteral("11-15") << true << s_nov15;
    QTest::newRow("the default end") << QStringLiteral("01-15") << true << s_jan15;
    QTest::newRow("Feb 29, which is a day of the year") << QStringLiteral("02-29") << true << MonthDay{2, 29};
    QTest::newRow("Dec 31") << QStringLiteral("12-31") << true << MonthDay{12, 31};

    QTest::newRow("Feb 30") << QStringLiteral("02-30") << false << MonthDay{};
    QTest::newRow("Apr 31") << QStringLiteral("04-31") << false << MonthDay{};
    QTest::newRow("month 13") << QStringLiteral("13-01") << false << MonthDay{};
    QTest::newRow("day 0") << QStringLiteral("01-00") << false << MonthDay{};
    QTest::newRow("one digit") << QStringLiteral("1-15") << false << MonthDay{};
    QTest::newRow("a whole date") << QStringLiteral("2026-11-15") << false << MonthDay{};
    QTest::newRow("slashes") << QStringLiteral("11/15") << false << MonthDay{};
    QTest::newRow("empty") << QString() << false << MonthDay{};
    QTest::newRow("letters") << QStringLiteral("no-vm") << false << MonthDay{};
}

void SeasonTest::parsesMonthDay()
{
    QFETCH(QString, text);
    QFETCH(bool, valid);
    QFETCH(MonthDay, expected);

    const std::optional<MonthDay> parsed = parseMonthDay(text);
    QCOMPARE(parsed.has_value(), valid);
    if (valid) {
        QVERIFY(*parsed == expected);
    }
}

void SeasonTest::formatsWhatItParses()
{
    // Two digits each, because that is what the schema's defaults are written
    // as and what parseMonthDay() insists on reading back.
    QCOMPARE(formatMonthDay(s_jan15), QStringLiteral("01-15"));
    QCOMPARE(formatMonthDay(MonthDay{2, 29}), QStringLiteral("02-29"));

    for (int month = 1; month <= 12; ++month) {
        for (int day = 1; day <= QDate(2000, month, 1).daysInMonth(); ++day) {
            const MonthDay monthDay{month, day};
            QVERIFY(parseMonthDay(formatMonthDay(monthDay)) == monthDay);
        }
    }
}

void SeasonTest::inSeason_data()
{
    QTest::addColumn<QDate>("today");
    QTest::addColumn<MonthDay>("start");
    QTest::addColumn<MonthDay>("end");
    QTest::addColumn<bool>("expected");

    // The user's own example, which wraps over New Year. Both ends are in.
    QTest::newRow("wrapping: the day before the start") << QDate(2026, 11, 14) << s_nov15 << s_jan15 << false;
    QTest::newRow("wrapping: the start") << QDate(2026, 11, 15) << s_nov15 << s_jan15 << true;
    QTest::newRow("wrapping: Dec 31") << QDate(2026, 12, 31) << s_nov15 << s_jan15 << true;
    QTest::newRow("wrapping: Jan 1") << QDate(2027, 1, 1) << s_nov15 << s_jan15 << true;
    QTest::newRow("wrapping: the end") << QDate(2027, 1, 15) << s_nov15 << s_jan15 << true;
    QTest::newRow("wrapping: the day after the end") << QDate(2027, 1, 16) << s_nov15 << s_jan15 << false;
    QTest::newRow("wrapping: July") << QDate(2026, 7, 1) << s_nov15 << s_jan15 << false;

    // One that does not wrap.
    const MonthDay dec1{12, 1};
    const MonthDay dec31{12, 31};
    QTest::newRow("within a year: Nov 30") << QDate(2026, 11, 30) << dec1 << dec31 << false;
    QTest::newRow("within a year: the start") << QDate(2026, 12, 1) << dec1 << dec31 << true;
    QTest::newRow("within a year: the end") << QDate(2026, 12, 31) << dec1 << dec31 << true;
    QTest::newRow("within a year: Jan 1") << QDate(2027, 1, 1) << dec1 << dec31 << false;

    // The same day twice is all year, not never.
    QTest::newRow("start == end: that day") << QDate(2026, 3, 3) << MonthDay{3, 3} << MonthDay{3, 3} << true;
    QTest::newRow("start == end: any other") << QDate(2026, 8, 20) << MonthDay{3, 3} << MonthDay{3, 3} << true;

    // Feb 29 as the question.
    QTest::newRow("Feb 29 inside a wrapping season")
        << QDate(2028, 2, 29) << MonthDay{12, 1} << MonthDay{3, 1} << true;
    QTest::newRow("Feb 29 outside one") << QDate(2028, 2, 29) << s_nov15 << s_jan15 << false;
    QTest::newRow("Feb 29 the day before a Mar 1 start")
        << QDate(2028, 2, 29) << MonthDay{3, 1} << MonthDay{4, 1} << false;

    // Feb 29 as a boundary. As a start it is the day after Feb 28, which in a
    // common year is Mar 1; as an end, the season runs through Feb 28 there.
    const MonthDay feb29{2, 29};
    QTest::newRow("start Feb 29, leap year: Feb 28") << QDate(2028, 2, 28) << feb29 << MonthDay{4, 1} << false;
    QTest::newRow("start Feb 29, leap year: Feb 29") << QDate(2028, 2, 29) << feb29 << MonthDay{4, 1} << true;
    QTest::newRow("start Feb 29, common year: Feb 28") << QDate(2027, 2, 28) << feb29 << MonthDay{4, 1} << false;
    QTest::newRow("start Feb 29, common year: Mar 1") << QDate(2027, 3, 1) << feb29 << MonthDay{4, 1} << true;
    QTest::newRow("end Feb 29, leap year: Feb 29") << QDate(2028, 2, 29) << s_nov15 << feb29 << true;
    QTest::newRow("end Feb 29, leap year: Mar 1") << QDate(2028, 3, 1) << s_nov15 << feb29 << false;
    QTest::newRow("end Feb 29, common year: Feb 28") << QDate(2027, 2, 28) << s_nov15 << feb29 << true;
    QTest::newRow("end Feb 29, common year: Mar 1") << QDate(2027, 3, 1) << s_nov15 << feb29 << false;
}

void SeasonTest::inSeason()
{
    QFETCH(QDate, today);
    QFETCH(MonthDay, start);
    QFETCH(MonthDay, end);
    QFETCH(bool, expected);

    QCOMPARE(Snow::inSeason(today, start, end), expected);
}

void SeasonTest::nextBoundary_data()
{
    QTest::addColumn<QDate>("today");
    QTest::addColumn<MonthDay>("start");
    QTest::addColumn<MonthDay>("end");
    QTest::addColumn<QDate>("expected");

    // In season: the boundary is the day after the end, over New Year if need be.
    QTest::newRow("in a wrapping season, before New Year")
        << QDate(2026, 11, 29) << s_nov15 << s_jan15 << QDate(2027, 1, 16);
    QTest::newRow("in a wrapping season, on its last day")
        << QDate(2027, 1, 15) << s_nov15 << s_jan15 << QDate(2027, 1, 16);
    // Out of season: the start, this year or next.
    QTest::newRow("out of a wrapping season, in summer")
        << QDate(2026, 7, 1) << s_nov15 << s_jan15 << QDate(2026, 11, 15);
    QTest::newRow("out of a wrapping season, the day it ended")
        << QDate(2027, 1, 16) << s_nov15 << s_jan15 << QDate(2027, 11, 15);
    QTest::newRow("out of a season within a year, after it")
        << QDate(2026, 12, 31) << MonthDay{3, 1} << MonthDay{4, 1} << QDate(2027, 3, 1);

    // Feb 29 boundaries land on the day the answer actually changes.
    QTest::newRow("start Feb 29, heading into a common year")
        << QDate(2026, 12, 1) << MonthDay{2, 29} << MonthDay{4, 1} << QDate(2027, 3, 1);
    QTest::newRow("start Feb 29, heading into a leap year")
        << QDate(2027, 12, 1) << MonthDay{2, 29} << MonthDay{4, 1} << QDate(2028, 2, 29);
    QTest::newRow("end Feb 29, in a common year")
        << QDate(2027, 2, 1) << s_nov15 << MonthDay{2, 29} << QDate(2027, 3, 1);
    QTest::newRow("end Feb 29, in a leap year")
        << QDate(2028, 2, 1) << s_nov15 << MonthDay{2, 29} << QDate(2028, 3, 1);
    QTest::newRow("today is Feb 29, in season until Mar 15")
        << QDate(2028, 2, 29) << MonthDay{2, 1} << MonthDay{3, 15} << QDate(2028, 3, 16);

    // Never, for a season that is all year.
    QTest::newRow("start == end") << QDate(2026, 6, 1) << MonthDay{6, 1} << MonthDay{6, 1} << QDate();
    QTest::newRow("Jan 1 to Dec 31") << QDate(2026, 6, 1) << MonthDay{1, 1} << MonthDay{12, 31} << QDate();
}

void SeasonTest::nextBoundary()
{
    QFETCH(QDate, today);
    QFETCH(MonthDay, start);
    QFETCH(MonthDay, end);
    QFETCH(QDate, expected);

    QCOMPARE(Snow::nextBoundary(today, start, end), expected);
}

void SeasonTest::aSeasonOfOneDayIsAllYear()
{
    // Somebody who set both dates to the same day has not asked for no snow at
    // all -- switching the effect off is how to ask for that.
    for (QDate day(2027, 1, 1); day.year() == 2027; day = day.addDays(1)) {
        QVERIFY(Snow::inSeason(day, MonthDay{5, 5}, MonthDay{5, 5}));
    }
}

void SeasonTest::theBoundaryIsAlwaysWhereTheAnswerChanges()
{
    // Over four years, so a leap year is in it, and for a handful of seasons:
    // the answer is the same on every day up to the boundary and different on
    // the boundary itself. This is the property SeasonClock rests on -- a timer
    // set for the start of that day fires exactly when the snow starts or stops.
    const QList<std::pair<MonthDay, MonthDay>> seasons{
        {s_nov15, s_jan15},
        {MonthDay{12, 1}, MonthDay{12, 31}},
        {MonthDay{2, 29}, MonthDay{3, 1}},
        {MonthDay{12, 31}, MonthDay{1, 1}},
    };

    for (const auto &[start, end] : seasons) {
        for (QDate today(2026, 1, 1); today.year() < 2030; today = today.addDays(1)) {
            const bool now = Snow::inSeason(today, start, end);
            const QDate boundary = Snow::nextBoundary(today, start, end);
            QVERIFY(boundary.isValid());
            QVERIFY(boundary > today);
            for (QDate day = today.addDays(1); day < boundary; day = day.addDays(1)) {
                QCOMPARE(Snow::inSeason(day, start, end), now);
            }
            QCOMPARE(Snow::inSeason(boundary, start, end), !now);
        }
    }
}

QTEST_GUILESS_MAIN(SeasonTest)

#include "seasontest.moc"
