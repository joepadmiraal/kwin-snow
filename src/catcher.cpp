/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "catcher.h"

#include "cap.h"

#include <core/output.h>
#include <effect/effectwindow.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace Snow
{

// How fast a window may be moved, in logical px/s, before it starts losing its
// snow. Low on purpose: a slow, careful drag keeps it, and anything brisker than
// that starts to lose some.
static constexpr qreal s_shedSpeed = 250.0;

// The travel past that speed in which a fling wears `shedReach` of the
// window's width into its snow, from the trailing edge inward. A share of the
// width rather than a width, so a window of any size clears in about as many
// shakes; and the setting is what decides whether that reads as snow coming
// off the corners a little at a time or the whole Cap going at once. A third of
// a second of a brisk 3000 px/s fling.
static constexpr qreal s_reachTravel = 1000.0;

// However small the window, that fling reaches at least this far in, in
// logical pixels. A share of a narrow window's width is hardly anything -- half
// of a 100 px window is 50 px -- and a small window, the easiest thing there is
// to fling about, would hold on to its snow longer than a big one is shaken
// clear. Under this width times the reach, the floor is what wears.
static constexpr qreal s_minimumReach = 100.0;

// Past this a move is not a move but a jump -- a window sent to another output,
// a script placing it -- and a window that was never in between carried its
// snow nowhere. A tenth of a 4K screen in a single frame at 240 fps.
static constexpr qreal s_jumpSpeed = 20000.0;

// How much of the window's own speed the snow it sheds leaves with. Only a
// nudge: it was wearing off rather than keeping up, so it drops more or less where
// the window left it instead of being flung after it.
static constexpr qreal s_shedCarry = 0.1;

QString catcherClassName(CatcherClass catcherClass)
{
    switch (catcherClass) {
    case CatcherClass::Window:
        return QStringLiteral("window");
    case CatcherClass::Panel:
        return QStringLiteral("panel");
    case CatcherClass::Ground:
        return QStringLiteral("ground");
    }
    Q_UNREACHABLE();
}

QString windowLabel(const KWin::EffectWindow *window)
{
    const QString caption = window->caption();
    if (!caption.isEmpty()) {
        return caption;
    }
    const QString windowClass = window->windowClass();
    return windowClass.isEmpty() ? QStringLiteral("<unnamed>") : windowClass;
}

Catcher::Catcher(CatcherClass catcherClass, KWin::EffectWindow *window, KWinOutput *output, const QRectF &geometry)
    : m_catcherClass(catcherClass)
    , m_window(window)
    , m_output(output)
    , m_geometry(geometry)
    , m_snowline(geometry.width())
{
}

void Catcher::setGeometry(const QRectF &geometry)
{
#ifndef QT_NO_DEBUG
    // Moving a Catcher is free: a Snowline is indexed in the Catcher's own
    // local X, so nothing short of a change of width can reach it (ADR-0001).
    // A drag calls this on every frame, so debug builds check that rather than
    // take it on trust.
    const bool sameWidth = geometry.width() == m_geometry.width();
    const Snowline before = m_snowline;
#endif

    if (geometry.width() == m_geometry.width()) {
        m_travel += geometry.left() - m_geometry.left();
    } else {
        m_travel = 0;
    }

    m_geometry = geometry;
    m_snowline.setWidth(geometry.width());

#ifndef QT_NO_DEBUG
    // Inside the guard as well as the snapshot above: a release Q_ASSERT still
    // compiles its condition, so a bare one here does not build without the
    // two locals it names.
    Q_ASSERT(!sameWidth || m_snowline == before);
#endif
}

qreal Catcher::surfaceAt(int column) const
{
    const qreal depth = hasRoundedCorners()
        ? m_snowline.depth(column) * capCornerRamp(column, m_snowline.columnCount())
        : m_snowline.depth(column);
    return m_geometry.top() - depth;
}

bool Catcher::isSolid(const Settings &settings) const
{
    switch (m_catcherClass) {
    case CatcherClass::Window:
        return settings.snowOnWindows;
    case CatcherClass::Panel:
        return settings.snowOnPanels;
    case CatcherClass::Ground:
        return settings.snowOnDesktop;
    }
    Q_UNREACHABLE();
}

bool Catcher::isCatching(const Settings &settings) const
{
    return isSolid(settings) && !isConcealed();
}

QList<ShedSnow> Catcher::shed(qreal delta, const Settings &settings)
{
    const qreal travel = std::exchange(m_travel, 0.0);

    if (!settings.shakeOffSnow || m_catcherClass != CatcherClass::Window || m_concealed || delta <= 0) {
        return {};
    }
    if (m_snowline.isEmpty()) {
        return {};
    }

    const qreal speed = std::abs(travel) / delta;
    if (speed <= s_shedSpeed || speed > s_jumpSpeed) {
        return {};
    }

    // How much snow comes off this frame, in logical pixels of depth summed
    // over Columns: a width of full-depth snow, so a deep Cap wears back as
    // fast as a shallow one, a Column of it at a time -- and a share of the
    // window's width, so a wide window loses a wider slab (s_reachTravel) --
    // and never less than a small window needs to come clear (s_minimumReach).
    const qreal share = std::clamp(settings.shedReach, 1, 100) / 100.0;
    const qreal reach = std::max(s_minimumReach, share * m_geometry.width());
    const qreal wear = (speed - s_shedSpeed) * delta / s_reachTravel * reach;
    qreal budget = wear / Snowline::columnWidth * settings.maxDepth;

    // From the trailing edge inward -- the right edge of a window moving left,
    // and the other way round -- past whatever an earlier fling left bare. The
    // rest of the Snowline stays exactly where it is: the snow is not slid
    // along, only worn off the corner it is being dragged away from.
    const int count = m_snowline.columnCount();
    const bool fromRight = travel < 0;
    const qreal drift = travel / delta * s_shedCarry;

    QList<ShedSnow> shed;
    for (int step = 0; step < count && budget > 0; ++step) {
        const int column = fromRight ? count - 1 - step : step;
        const qreal depth = m_snowline.depth(column);
        if (depth <= 0) {
            continue;
        }

        const qreal taken = std::min(depth, budget);
        budget -= taken;
        m_snowline.setDepth(column, depth - taken);

        // What falls is what was drawn, and over a rounded corner that is less
        // than the Column held (surfaceAt).
        const qreal drawn = hasRoundedCorners() ? taken * capCornerRamp(column, count) : taken;
        if (drawn > 0) {
            shed.append(ShedSnow{m_geometry.left() + m_snowline.columnCentre(column), m_geometry.top(), drawn, drift, this});
        }
    }
    return shed;
}

void Catcher::deposit(int column, qreal mass, const Settings &settings)
{
    m_snowline.deposit(column, mass, settings.maxDepth);
}

void Catcher::settle(qreal delta, const Settings &settings)
{
    if (m_snowline.isEmpty()) {
        // Most Catchers on a busy desktop are bare -- anything under a window,
        // and anything that has just melted out -- and there is nothing for
        // either pass to do to a Snowline of zeroes.
        return;
    }

    m_snowline.relax(delta);

    // A class that has been switched off stops catching at once, but its
    // Snowlines are not cleared: they melt, faster than they were melting, and
    // the Caps go with them (spec: Behaviour, "Settings changed"). They go on
    // relaxing while they do, because a pile that is melting is still a pile.
    m_snowline.melt(delta, meltRateFor(isSolid(settings), settings.meltRate));
}

QString Catcher::describe() const
{
    return QStringLiteral("%1 on %2  surface y=%3 x=[%4,%5]  %6  snowline: %7")
        .arg(catcherClassName(m_catcherClass),
             m_output ? m_output->name() : QStringLiteral("<no output>"))
        .arg(m_geometry.top())
        .arg(m_geometry.left())
        .arg(m_geometry.right())
        .arg(m_window ? windowLabel(m_window) : QStringLiteral("(the ground)"),
             m_snowline.describe());
}

} // namespace Snow
