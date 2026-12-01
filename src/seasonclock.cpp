/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "seasonclock.h"

#include "snowlogging.h"

#include <QSocketNotifier>

#include <cerrno>
#include <cstdint>
#include <cstring>

#include <sys/timerfd.h>
#include <unistd.h>

namespace Snow
{

SeasonClock::SeasonClock(QObject *parent)
    : QObject(parent)
{
    m_timerFd = timerfd_create(CLOCK_REALTIME, TFD_NONBLOCK | TFD_CLOEXEC);
    if (m_timerFd < 0) {
        // Not something a Linux this effect can run on does, but the cost of
        // failing here is the season never turning, not a crash: the answer
        // given at load and at every reconfigure is still right.
        qCWarning(KWIN_EFFECT_SNOW) << "No timerfd:" << std::strerror(errno)
                                    << "-- the season will only be checked at load and on Apply";
        return;
    }

    m_notifier = new QSocketNotifier(m_timerFd, QSocketNotifier::Read, this);
    m_notifier->setEnabled(false);
    connect(m_notifier, &QSocketNotifier::activated, this, &SeasonClock::timerReadable);
}

SeasonClock::~SeasonClock()
{
    if (m_timerFd >= 0) {
        // The notifier is a child and goes with this object, but after this
        // line; it must not be left watching a descriptor that is closed.
        delete m_notifier;
        m_notifier = nullptr;
        ::close(m_timerFd);
    }
}

void SeasonClock::setSeason(std::optional<Season> season)
{
    m_season = season;
    evaluate();
}

void SeasonClock::evaluate()
{
    // Local time on purpose: the season turns at the user's midnight, not at
    // UTC's (ticket 15).
    const QDate today = QDate::currentDate();

    bool inSeason = true;
    QDate boundary;
    if (m_season) {
        inSeason = Snow::inSeason(today, m_season->start, m_season->end);
        boundary = nextBoundary(today, m_season->start, m_season->end);
    }

    // The start of that day, local. On a day whose midnight a DST change skips,
    // Qt moves forward to the first moment that exists, which is still the
    // start of that day.
    m_nextChange = boundary.isValid() ? boundary.startOfDay() : QDateTime();
    arm(m_nextChange);

    if (inSeason != m_inSeason) {
        m_inSeason = inSeason;
        Q_EMIT changed();
    }
}

void SeasonClock::arm(const QDateTime &moment)
{
    if (m_timerFd < 0) {
        return;
    }

    // A zero it_value disarms, which is what a season that never turns -- or
    // no season at all -- wants.
    itimerspec spec{};
    int flags = 0;
    if (moment.isValid()) {
        spec.it_value.tv_sec = moment.toSecsSinceEpoch();
        flags = TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET;
    }

    if (timerfd_settime(m_timerFd, flags, &spec, nullptr) < 0) {
        qCWarning(KWIN_EFFECT_SNOW) << "Could not set the season timer:" << std::strerror(errno);
        m_notifier->setEnabled(false);
        return;
    }

    m_notifier->setEnabled(moment.isValid());
}

void SeasonClock::timerReadable()
{
    // Drained either way. ECANCELED is the wall clock having been stepped --
    // a date set by hand, NTP, a resume from sleep -- which says nothing about
    // whether the boundary has passed, only that the timer can no longer tell:
    // so it is asked again, the same as when the timer fires.
    std::uint64_t expirations = 0;
    const ssize_t read = ::read(m_timerFd, &expirations, sizeof(expirations));
    const bool stepped = read < 0 && errno == ECANCELED;
    if (read < 0 && errno == EAGAIN) {
        return;
    }

    qCDebug(KWIN_EFFECT_SNOW).noquote()
        << (stepped ? "Snow season: the wall clock moved, checking the date again"
                    : "Snow season: a boundary has come round");

    evaluate();
}

} // namespace Snow
