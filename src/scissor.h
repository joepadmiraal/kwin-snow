/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "kwincompat.h"

#ifndef SNOW_KWIN_LEGACY_API
#include <core/region.h>
#endif
#include <core/rendertarget.h>

namespace Snow
{

/**
 * @a deviceRegion -- what a frame may put on screen, as SnowEffect keeps it --
 * in the coordinates GLVertexBuffer scissors in, which are the render target's
 * own and not the output's.
 *
 * The two differ by the render target's content transform. On the DRM backend
 * that is at least a vertical flip (DrmEglLayer renders with the output's
 * transform combined with FlipY), and on a rotated output a rotation as well;
 * nested in a window it is nothing at all, which is why a scissor that skips
 * this is right in the dev loop and wrong on real hardware. Skipping it clips
 * every draw to the mirror image of the region: invisible on a frame that
 * repaints the whole output, which is its own mirror image, and on any smaller
 * one a Cap whose strip was just repainted under it is not drawn back -- it
 * blinks out until the next frame of the snow's own.
 *
 * This is the mapping KWin's item renderer does on the same region before its
 * own scissored draws (ItemRendererOpenGL::renderItem).
 */
inline KWinRegion scissorRegion(const KWin::RenderTarget &renderTarget, const KWinRegion &deviceRegion)
{
#ifdef SNOW_KWIN_LEGACY_API
    // Already there: before 6.6 the region comes through
    // RenderViewport::mapToRenderTarget(), which applies the transform.
    Q_UNUSED(renderTarget)
    return deviceRegion;
#else
    return renderTarget.transform().map(deviceRegion & renderTarget.transformedRect(),
                                        renderTarget.transformedSize());
#endif
}

} // namespace Snow
