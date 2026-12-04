/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "densityslider.h"

#include <KLocalizedString>

#include <QSignalBlocker>

#include <algorithm>

#include <cmath>

namespace Snow
{

DensitySlider::DensitySlider(QWidget *parent)
    : QSlider(Qt::Horizontal, parent)
    // The schema's default, which is on a notch: a slider nobody has loaded yet
    // has to report the density its handle shows.
    , m_density(5.0)
{
    setRange(0, notches().size() - 1);
    setSingleStep(1);
    setPageStep(1);
    setTickPosition(QSlider::TicksBelow);
    setTickInterval(1);

    // Belt and braces with USER above, as MonthDayEdit does: this is the
    // property KConfigDialogManager reads first.
    setProperty("kcfg_property", QByteArray("density"));

    setValue(notches().indexOf(m_density));

    // QSlider's own value is the notch, which is what a screen reader would
    // otherwise announce: "3" for density 1.
    updateAccessibleDescription();
    connect(this, &DensitySlider::densityChanged, this, &DensitySlider::updateAccessibleDescription);

    connect(this, &QSlider::valueChanged, this, &DensitySlider::pickNotch);
    // A density off the notches rests on the nearest one, and moving the handle
    // to where it already is changes no value, so valueChanged alone would leave
    // that notch impossible to pick. Any move the user makes -- a key, a click,
    // a drag that ends where it started -- picks the notch it lands on.
    // actionTriggered comes before the move is applied, with sliderPosition()
    // already where it is going.
    connect(this, &QAbstractSlider::actionTriggered, this, [this] {
        pickNotch(sliderPosition());
    });
    connect(this, &QAbstractSlider::sliderReleased, this, [this] {
        pickNotch(value());
    });
}

void DensitySlider::pickNotch(int notch)
{
    const double density = notches().at(notch);
    if (density != m_density) {
        m_density = density;
        Q_EMIT densityChanged(m_density);
    }
}

void DensitySlider::updateAccessibleDescription()
{
    setAccessibleDescription(i18nc("@info:whatsthis Spoken for the Snowfall slider; %1 is the density", "Density %1", m_density));
}

const QList<double> &DensitySlider::notches()
{
    static const QList<double> notches{0.1, 0.25, 0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    return notches;
}

double DensitySlider::density() const
{
    return m_density;
}

void DensitySlider::setDensity(double density)
{
    density = std::clamp(density, lightest(), heaviest());

    // The nearest notch on a ratio scale, which is how the notches are spaced.
    int nearest = 0;
    for (int notch = 1; notch < notches().size(); ++notch) {
        if (std::abs(std::log(notches().at(notch) / density)) < std::abs(std::log(notches().at(nearest) / density))) {
            nearest = notch;
        }
    }

    {
        const QSignalBlocker blocker(this);
        setValue(nearest);
    }
    if (density != m_density) {
        m_density = density;
        Q_EMIT densityChanged(m_density);
    }
}

void DensitySlider::sliderChange(SliderChange change)
{
    // KConfigDialogManager hands every bound widget with a `minimum` and a
    // `maximum` the schema's bounds, which here would turn 0.1..10 into notches
    // 0..10 and leave the heavy end two notches short. The range is the notches.
    if (change == SliderRangeChange && (minimum() != 0 || maximum() != notches().size() - 1)) {
        setRange(0, notches().size() - 1);
        return;
    }
    QSlider::sliderChange(change);
}

double DensitySlider::lightest() const
{
    return notches().constFirst();
}

double DensitySlider::heaviest() const
{
    return notches().constLast();
}

} // namespace Snow
