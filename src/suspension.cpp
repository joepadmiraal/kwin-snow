/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "suspension.h"

#include "seasonclock.h"
#include "snowlogging.h"

#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <idledetector.h>
#include <input.h>

namespace Snow
{

// How long the session has to go untouched before the snow stops.
//
// Long enough that it is not something anybody watches happen: Plasma's own
// defaults dim the screen at five minutes, so by the time this fires the
// desktop is on its way out anyway. Deliberately not a setting -- neither of
// the spec's Configuration tables has a key for it, and a user who wants the
// snow to cost less sooner has the frame rate cap, which is the knob that
// actually answers that question.
static constexpr std::chrono::minutes s_idleTimeout(5);

Suspension::Suspension(std::optional<Season> season, QObject *parent)
    : QObject(parent)
{
    // Before anything is asked of it below, so that the effect switched on in
    // July comes up suspended rather than snowing for a frame first.
    m_seasonClock = new SeasonClock(this);
    m_seasonClock->setSeason(season);
    logSeason(season);
    connect(m_seasonClock, &SeasonClock::changed, this, &Suspension::update);

    // FollowsInhibitors is what keeps the snow falling through a film: a player
    // that says the user is watching it holds the session awake, and KWin's
    // idle detection already honours that. Without it the snow would stop
    // halfway through anything watched rather than clicked through.
    //
    // The detector registers itself with KWin's input redirection when it is
    // constructed, so there has to be one to register with; there is no
    // compositor without input, but this is a plugin and a null dereference in
    // here takes the whole session down.
    if (KWin::input()) {
#ifdef SNOW_KWIN_LEGACY_API
        // Before 6.6 there is no operating mode to pick: every detector
        // registered with the input redirection follows inhibitors.
        m_idleDetector = std::make_unique<KWin::IdleDetector>(s_idleTimeout);
#else
        m_idleDetector = std::make_unique<KWin::IdleDetector>(s_idleTimeout,
                                                              KWin::IdleDetector::OperatingMode::FollowsInhibitors);
#endif

        connect(m_idleDetector.get(), &KWin::IdleDetector::idle, this, [this] {
            m_isIdle = true;
            update();
        });
        connect(m_idleDetector.get(), &KWin::IdleDetector::resumed, this, [this] {
            m_isIdle = false;
            update();
        });
    } else {
        qCWarning(KWIN_EFFECT_SNOW) << "No input redirection: the snow will not stop when the session goes idle";
    }

    connect(KWin::effects, &KWin::EffectsHandler::screenLockingChanged, this, &Suspension::update);
    connect(KWin::effects, &KWin::EffectsHandler::windowActivated, this, &Suspension::watchActiveWindow);

    // The backstop, and the reason it is worth having one: the cost of missing
    // a reason to start again is snow that never falls again, where the cost of
    // asking too often is two pointer reads. A fullscreen window that goes away
    // without anything else being activated is the case in mind.
    connect(KWin::effects, &KWin::EffectsHandler::stackingOrderChanged, this, &Suspension::update);

    // The effect can be switched on at any time, so the world already exists:
    // evaluate it rather than assume the snow is running. Answering before the
    // first update() is what stops that one reporting the load as a change, so
    // that the line below is the one that reports it -- once, always, and
    // whichever way it came out.
    m_reason = currentReason();
    watchActiveWindow();

    qCDebug(KWIN_EFFECT_SNOW).noquote() << "Snow" << describe();
}

Suspension::~Suspension() = default;

void Suspension::setSeason(std::optional<Season> season)
{
    // A changed answer arrives through SeasonClock::changed and update(); an
    // unchanged one -- the season switched on while today is in it -- changes
    // nothing here, but is still worth the line saying when it will end.
    m_seasonClock->setSeason(season);
    logSeason(season);
}

void Suspension::logSeason(const std::optional<Season> &season) const
{
    if (!season) {
        return;
    }

    const QDateTime next = m_seasonClock->nextChange();
    qCDebug(KWIN_EFFECT_SNOW).noquote()
        << "Snow season" << formatMonthDay(season->start) << "to" << formatMonthDay(season->end) << "--"
        << (m_seasonClock->isInSeason() ? "in season" : "out of season")
        << (next.isValid() ? QStringLiteral("until %1").arg(next.toString(Qt::ISODate)) : QStringLiteral("all year"));
}

bool Suspension::isDrawn() const
{
    if (!m_reason) {
        return true;
    }

    switch (*m_reason) {
    case SuspensionReason::OutOfSeason:
    case SuspensionReason::FullscreenWindow:
    case SuspensionReason::SessionLocked:
        return false;
    case SuspensionReason::SessionIdle:
        return true;
    }

    return true;
}

QString Suspension::describe() const
{
    if (!m_reason) {
        return QStringLiteral("falling");
    }

    switch (*m_reason) {
    case SuspensionReason::OutOfSeason:
        return QStringLiteral("suspended: out of season");
    case SuspensionReason::FullscreenWindow:
        return QStringLiteral("suspended: a fullscreen window is active");
    case SuspensionReason::SessionLocked:
        return QStringLiteral("suspended: the session is locked");
    case SuspensionReason::SessionIdle:
        return QStringLiteral("frozen: the session is idle");
    }

    return QStringLiteral("falling");
}

std::optional<SuspensionReason> Suspension::currentReason() const
{
    // The order is not only for the log. The reasons that take the effect out
    // of the frame come first, so that a fullscreen film left running until the
    // session goes idle is still reported as the fullscreen window it is --
    // reporting it as idle would leave the snow drawn over it.
    //
    // The season goes first of all. It takes the effect out of the frame as
    // well, so it can, and it is the reason that lasts longest: a session
    // locked in July is out of season before it is locked, and the log says
    // the one that will still be true tomorrow. It is also the one whose
    // coming and going clears the snow (SnowEffect::suspensionChanged), which
    // only works if a lock or a fullscreen window cannot hide it.
    if (!m_seasonClock->isInSeason()) {
        return SuspensionReason::OutOfSeason;
    }

    if (KWin::effects->isScreenLocked()) {
        return SuspensionReason::SessionLocked;
    }

    // "Fullscreen window active" (spec: Behaviour) read literally: the window
    // with the focus. A fullscreen window on one output and work on another is
    // then snowed on again the moment the work is what has the focus, which is
    // also the moment its desktop is what the user is looking at.
    const KWin::EffectWindow *active = KWin::effects->activeWindow();
    if (active && active->isFullScreen()) {
        return SuspensionReason::FullscreenWindow;
    }

    if (m_isIdle) {
        return SuspensionReason::SessionIdle;
    }

    return {};
}

void Suspension::watchActiveWindow()
{
    // Only the active window's fullscreen state matters, so there is only ever
    // one of these connections rather than one per window: a window that goes
    // fullscreen while it has the focus is the ordinary case, and one that was
    // already fullscreen when it got the focus arrives through windowActivated.
    QObject::disconnect(m_fullScreenWatch);

    if (KWin::EffectWindow *active = KWin::effects->activeWindow()) {
        m_fullScreenWatch = connect(active, &KWin::EffectWindow::windowFullScreenChanged,
                                    this, &Suspension::update);
    }

    update();
}

void Suspension::update()
{
    const std::optional<SuspensionReason> reason = currentReason();
    if (reason == m_reason) {
        return;
    }

    m_reason = reason;

    // The one line that says whether the effect is costing anything, which is
    // what makes this checkable in the nested session; see docs/development.md.
    qCDebug(KWIN_EFFECT_SNOW).noquote() << "Snow" << describe();

    Q_EMIT changed();
}

} // namespace Snow
