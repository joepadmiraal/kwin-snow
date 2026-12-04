/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include <QList>
#include <QSlider>

namespace Snow
{

/**
 * The Snowfall slider, bound to the real-valued `density` key.
 *
 * A QSlider only holds whole numbers, and `density` goes below 1 -- the old
 * minimum, which some found was still too much snow. So the slider's own value
 * is a notch, and each notch stands for a density: a few fractions at the
 * sparse end, then the whole numbers 1 to 10 that the slider always had.
 * Notches rather than an even scale of tenths, because 0.1 to 1 is as big a
 * step to the eye as 1 to 10 is, and an even scale would give it one notch.
 *
 * A density that is not on a notch -- a hand-edited kwinrc -- is kept as it is
 * until the slider is touched, with the slider resting on the nearest notch, so
 * opening the dialog and pressing OK does not round anyone's setting. Touching
 * it, even to put the handle back where it was, picks that notch.
 */
class DensitySlider : public QSlider
{
    Q_OBJECT
    Q_PROPERTY(double density READ density WRITE setDensity NOTIFY densityChanged USER true)
    Q_PROPERTY(double lightest READ lightest CONSTANT)
    Q_PROPERTY(double heaviest READ heaviest CONSTANT)

public:
    explicit DensitySlider(QWidget *parent = nullptr);

    /** The densities the notches stand for, sparse to heavy. */
    static const QList<double> &notches();

    double density() const;
    void setDensity(double density);

    /** The ends of the scale, which have to be the schema's bounds. */
    double lightest() const;
    double heaviest() const;

Q_SIGNALS:
    void densityChanged(double density);

protected:
    void sliderChange(SliderChange change) override;

private:
    void pickNotch(int notch);
    void updateAccessibleDescription();

    double m_density;
};

} // namespace Snow
