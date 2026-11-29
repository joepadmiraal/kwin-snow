/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "season.h"

#include <QDateTime>
#include <QObject>

#include <optional>

class QSocketNotifier;

namespace Snow
{

/**
 * Whether it is the snowy season today, kept up to date without polling.
 *
 * One timer, set for the next local midnight at which the answer changes, and
 * nothing else running in between: switching the effect on in July costs one
 * armed timer until Nov 15.
 *
 * The timer is a Linux timerfd on CLOCK_REALTIME rather than a QTimer, and
 * that choice is the whole of this class. A QTimer counts monotonic time,
 * which stands still while the machine sleeps, so a laptop shut on Jan 14 and
 * opened on Jan 20 would find its timer with six days still to run and keep
 * snowing. The two other fixes ticket 15 weighed both fall short:
 *
 * - **Rechecking on the idle detector's resume.** A resume from sleep is not
 *   necessarily an idle resume -- a lid opened onto the lock screen and
 *   unlocked within the five minutes never went idle in KWin's eyes.
 * - **Rechecking every day at local midnight.** That is another QTimer, so it
 *   slides across a sleep in exactly the same way; it narrows the error to a
 *   day of awake time without removing it, and it wakes the compositor 365
 *   times a year to find nothing has changed.
 *
 * A CLOCK_REALTIME timer is set for a moment on the wall clock, which goes on
 * moving while the machine sleeps, so a boundary slept through fires the
 * moment the machine is awake again. TFD_TIMER_CANCEL_ON_SET covers the other
 * way the wall clock moves: a step -- somebody setting the date, NTP correcting
 * a clock that was far out, and on Linux a resume from sleep as well -- cancels
 * the timer, which wakes it, and it re-evaluates and re-arms. A slow NTP slew
 * is not a step and needs nothing, because the timer is absolute.
 *
 * What it does not notice is the time zone changing under it: CLOCK_REALTIME
 * is UTC, so a user who flies across the date line has the season turn at
 * their old midnight rather than their new one -- and only on the one day the
 * season turns. That is not worth a watcher on /etc/localtime.
 */
class SeasonClock : public QObject
{
    Q_OBJECT

public:
    /** In season for every day, until setSeason() says otherwise. */
    explicit SeasonClock(QObject *parent = nullptr);
    ~SeasonClock() override;

    /**
     * Follow @a season, or nothing at all when the effect is not seasonal.
     *
     * Re-evaluates straight away rather than at the next boundary, which is
     * what makes a season changed in the KCM apply on Apply, and what makes the
     * answer right at load.
     */
    void setSeason(std::optional<Season> season);

    /** Whether today is in the season. Always true when there is none. */
    bool isInSeason() const
    {
        return m_inSeason;
    }

    /** The moment the answer above next changes, or an invalid one for never. */
    QDateTime nextChange() const
    {
        return m_nextChange;
    }

Q_SIGNALS:
    /** isInSeason() has changed. */
    void changed();

private:
    /** Ask the date again, re-arm for the boundary after it, and say if the answer moved. */
    void evaluate();

    /** Fire at @a moment, or never when it is invalid. */
    void arm(const QDateTime &moment);

    /** The timer fired or was cancelled by a clock step: either way, look again. */
    void timerReadable();

    std::optional<Season> m_season;
    bool m_inSeason = true;
    QDateTime m_nextChange;

    int m_timerFd = -1;
    QSocketNotifier *m_notifier = nullptr;
};

} // namespace Snow
