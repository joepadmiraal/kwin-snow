/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

/**
 * The KWin types the effect is written against, under names that hold across
 * the two API generations it builds for (ADR-0002).
 *
 * KWin 6.6 renamed the effect-facing `Output` to `LogicalOutput` and replaced
 * QRegion/QRect with its own `Region`/`Rect`. It also changed what the region
 * handed to paintScreen/paintWindow means: from 6.6 it is in device pixels,
 * before that in global logical ones. The names below paper over the first
 * change only; the second is dealt with where the region comes in
 * (SnowEffect::paintScreen), so that everything past it -- the painters, the
 * probe -- only ever sees device pixels.
 *
 * SNOW_KWIN_LEGACY_API is defined by CMake for KWin older than 6.6. The legacy
 * line that is built and tested is 6.3 (Debian 13); 6.4 and 6.5 are not.
 */

#ifdef SNOW_KWIN_LEGACY_API

#include <QRect>
#include <QRegion>

namespace KWin
{
class Output;
}

namespace Snow
{
using KWinOutput = KWin::Output;
using KWinRegion = QRegion;
using KWinRect = QRect;
}

#else

namespace KWin
{
class LogicalOutput;
class Rect;
class Region;
}

namespace Snow
{
using KWinOutput = KWin::LogicalOutput;
using KWinRegion = KWin::Region;
using KWinRect = KWin::Rect;
}

#endif
