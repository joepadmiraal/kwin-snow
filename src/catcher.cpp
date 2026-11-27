/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "catcher.h"

#include "cap.h"

#include <core/output.h>
#include <effect/effectwindow.h>

#include <cmath>
#include <utility>

namespace Snow
{

// How fast a window may be moved, in logical px/s, before it starts losing its
// snow. Low on purpose: a slow, careful drag keeps it, and anything brisker than
// that starts to lose some.
static constexpr qreal s_shedSpeed = 250.0;

// How much of the travel past that speed the snow fails to follow. The rest it
// keeps up with: a fling of a whole screen width sheds a strip, not the lot,
// and it takes shaking a window about to clear it.
static constexpr qreal s_slipShare = 0.5;

// Past this a move is not a move but a jump -- a window sent to another output,
// a script placing it -- and a window that was never in between carried its
// snow nowhere. A tenth of a 4K screen in a single frame at 240 fps.
static constexpr qreal s_jumpSpeed = 20000.0;

// How much of the window's own speed the snow it sheds leaves with. Only a
// nudge: it was slipping rather than keeping up, so it drops more or less where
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

Catcher::Catcher(CatcherClass catcherClass, KWin::EffectWindow *window, KWin::LogicalOutput *output, const QRectF &geometry)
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

    const auto keep = [this] {
        m_slip = 0;
        return QList<ShedSnow>();
    };

    if (!settings.shakeOffSnow || m_catcherClass != CatcherClass::Window || m_concealed || delta <= 0) {
        return keep();
    }
    if (m_snowline.isEmpty()) {
        return keep();
    }

    const qreal speed = std::abs(travel) / delta;
    if (speed <= s_shedSpeed || speed > s_jumpSpeed) {
        return keep();
    }

    m_slip += (speed - s_shedSpeed) * delta * s_slipShare;
    const int columns = int(m_slip / Snowline::columnWidth);
    if (columns == 0) {
        return {};
    }
    m_slip -= columns * Snowline::columnWidth;

    // Opposite to the move: the window goes left and out from under its snow,
    // which is the snow going right as far as the window is concerned.
    const int shift = travel < 0 ? columns : -columns;
    const int count = m_snowline.columnCount();

    // The corner ramp first, read off the Snowline as it stands: the snow that
    // falls is the snow that was drawn, and over a rounded corner that is less
    // than the Column holds (surfaceAt).
    const int firstShed = shift > 0 ? std::max(0, count - columns) : 0;
    QList<qreal> drawn;
    for (int column = firstShed; column < std::min(count, firstShed + columns); ++column) {
        drawn.append(m_snowline.depth(column) * capCornerRamp(column, count));
    }

    m_snowline.slide(shift);

    QList<ShedSnow> shed;
    const qreal drift = travel / delta * s_shedCarry;
    for (int index = 0; index < drawn.size(); ++index) {
        if (drawn.at(index) <= 0) {
            continue;
        }
        // Where the Column would be now had it stayed on: past the edge, by as
        // far as it slid beyond it.
        const int column = firstShed + index + shift;
        shed.append(ShedSnow{m_geometry.left() + m_snowline.columnCentre(column), m_geometry.top(),
                             drawn.at(index), drift});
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
