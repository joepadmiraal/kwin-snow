/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "flakepainter.h"

#include "flakesprite.h"
#include "scissor.h"
#include "snowlogging.h"

#include <QMatrix4x4>
#include <QTransform>
#include <QVector2D>
#include <QVector4D>

#ifndef SNOW_KWIN_LEGACY_API
#include <core/region.h>
#endif
#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effecthandler.h>
#include <opengl/glutils.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace Snow
{

/*
    How many depth planes the `depth` style is drawn in.

    A Flake's opacity under that style is a function of its z alone, and the
    generated shader has one modulation for a whole draw -- so a Flake's own
    opacity would mean either a draw per Flake or a shader of our own, and the
    ticket asks for the draw to be batched. Cutting the field into planes and
    drawing a plane at a time gives back the batch: the size, the fall speed and
    the landing mass still vary continuously per Flake, and only the opacity is
    quantised, in steps of 0.7 / 8 that nothing in a field of moving snow
    resolves.

    Drawing them far plane first is the other half of the parallax: near Flakes
    then blend over distant ones rather than in whatever order the population
    list happens to be in.
*/
static constexpr int s_depthPlanes = 8;

// A quad is two triangles, and a triangle is three vertices.
static constexpr int s_verticesPerFlake = 6;

FlakePainter::FlakePainter() = default;

FlakePainter::~FlakePainter()
{
    if (!m_blob.texture && !m_crystal.texture) {
        return;
    }

    // A texture is a handle in a GL context, and an effect is not unloaded with
    // one current. Making it current is what lets these go back rather than be
    // deleted against whatever context happens to be bound.
    KWin::effects->makeOpenGLContextCurrent();
    m_blob.texture.reset();
    m_crystal.texture.reset();
}

KWin::GLTexture *FlakePainter::textureFor(FlakeStyle style)
{
    const bool crystal = style == FlakeStyle::Crystal;
    Sprite &sprite = crystal ? m_crystal : m_blob;

    // `blob` and `depth` are the same sprite: what depth adds is a size and an
    // opacity per Flake, not a different shape (spec: Configuration).
    if (!sprite.uploaded) {
        sprite.uploaded = true;
        sprite.texture = KWin::GLTexture::upload(crystal ? crystalSpriteImage() : blobSpriteImage());

        if (sprite.texture) {
            // Linear, because a sprite is drawn at whatever size the Flake's
            // radius and z make it and lands on the pixel grid nowhere in
            // particular; nearest would make the snow crawl.
            sprite.texture->setFilter(GL_LINEAR);
            // Clamped, because a quad's edge samples the transparent rim of the
            // image and must not wrap round to the opaque middle.
            sprite.texture->setWrapMode(GL_CLAMP_TO_EDGE);
        } else {
            qCWarning(KWIN_EFFECT_SNOW) << "Could not upload the Flake sprite; the snow will fall unseen";
        }
    }

    return sprite.texture.get();
}

/** Write the two triangles of one sprite over the s_verticesPerFlake at @a out. */
static void writeFlake(KWin::GLVertex2D *out, const QPointF &centre, qreal half,
                       const FlakeSprite &sprite, const std::array<QVector2D, 4> &texcoords)
{
    const qreal cosine = std::cos(sprite.rotation);
    const qreal sine = std::sin(sprite.rotation);

    // Where the sprite's own X and Y axes land on screen: the columns of
    // Rz(rotation) * Ry(tiltY) * Rx(tiltX), with the depth row dropped -- an
    // orthographic projection, so a crystal turned edge-on is a sliver. With
    // no tilt it is the plain rotation, and the extra trigonometry is skipped.
    qreal ux = cosine, uy = sine; // the image's X axis
    qreal vx = -sine, vy = cosine; // the image's Y axis
    if (sprite.tiltX != 0 || sprite.tiltY != 0) {
        const qreal cx = std::cos(sprite.tiltX), sx = std::sin(sprite.tiltX);
        const qreal cy = std::cos(sprite.tiltY), sy = std::sin(sprite.tiltY);
        // Ry * Rx applied to (1,0,0) is (cy, 0, -sy); to (0,1,0) it is
        // (sy*sx, cx, cy*sx). Only their x and y go on through Rz.
        const qreal ax = cy, ay = 0;
        const qreal bx = sy * sx, by = cx;
        ux = cosine * ax - sine * ay;
        uy = sine * ax + cosine * ay;
        vx = cosine * bx - sine * by;
        vy = sine * bx + cosine * by;
    }

    const auto corner = [&](qreal dx, qreal dy) {
        return QVector2D(centre.x() + dx * ux + dy * vx,
                         centre.y() + dx * uy + dy * vy);
    };

    const std::array<QVector2D, 4> corners = {
        corner(-half, -half),
        corner(half, -half),
        corner(half, half),
        corner(-half, half),
    };

    int vertex = 0;
    for (const int index : {0, 1, 2, 0, 2, 3}) {
        out[vertex++] = KWin::GLVertex2D{
            .position = corners.at(index),
            .texcoord = texcoords.at(index),
        };
    }
}

/** The bounding rect of @a deviceRegion, in global logical pixels. */
static auto logicalBounds(const KWin::RenderViewport &viewport, const KWinRegion &deviceRegion)
{
#ifdef SNOW_KWIN_LEGACY_API
    // KWin before 6.6 maps logical to device and not back. The mapping is
    // affine -- an offset, the output's scale and its rotation -- so three
    // points pin it down and its inverse is the way back.
    const QPointF origin = viewport.mapToRenderTarget(QPointF(0, 0));
    const QPointF xAxis = viewport.mapToRenderTarget(QPointF(1, 0)) - origin;
    const QPointF yAxis = viewport.mapToRenderTarget(QPointF(0, 1)) - origin;
    const QTransform toDevice(xAxis.x(), xAxis.y(), yAxis.x(), yAxis.y(), origin.x(), origin.y());
    return toDevice.inverted().mapRect(QRectF(deviceRegion.boundingRect()));
#else
    return viewport.mapFromDeviceCoordinates(KWin::RectF(deviceRegion.boundingRect()));
#endif
}

/** Which depth plane @a flake is drawn in, of @a planes. */
static int planeOf(const Flake &flake, int planes)
{
    return std::clamp(int(flake.z * planes), 0, planes - 1);
}

void FlakePainter::paint(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                         const QList<Flake> &flakes, FlakeStyle style, bool tumble,
                         const KWinRegion &deviceRegion)
{
    if (flakes.isEmpty() || !KWin::effects->isOpenGLCompositing()) {
        return;
    }

    // Nothing is being repainted, so nothing of this can reach the screen: the
    // scissored draw below over an empty region emits nothing whatever is in
    // the buffer. Said here rather than left to that, so the vertices are not
    // built to be thrown away.
    if (deviceRegion.isEmpty()) {
        return;
    }

    KWin::GLTexture *texture = textureFor(style);
    if (!texture) {
        return;
    }

    // A cheap first cut at the region below, in the flakes' own global logical
    // pixels: the bounding rect of what is being repainted, grown by more than
    // the largest sprite's own half extent (spriteFor's `s_blobSpan` over the
    // widest radius is a couple of dozen logical pixels) so a Flake just
    // outside it is not dropped where its own sprite would still have reached
    // in. The scissor below is what actually clips; this only keeps the
    // vertices of a population that is nowhere near the region from being
    // built at all, which is most of them on the small repaints something else
    // asks for.
    static constexpr qreal s_clipMargin = 32;
    const auto logicalClip = logicalBounds(viewport, deviceRegion)
                                 .marginsAdded(QMarginsF(s_clipMargin, s_clipMargin, s_clipMargin, s_clipMargin));

    // An image uploaded into a texture arrives upside down, so the corners of
    // the sprite come from the texture's own matrix rather than from 0 and 1.
    const QMatrix4x4 textureMatrix = texture->matrix(KWin::NormalizedCoordinates);
    const std::array<QVector2D, 4> texcoords = {
        QVector2D(textureMatrix.map(QPointF(0, 0))),
        QVector2D(textureMatrix.map(QPointF(1, 0))),
        QVector2D(textureMatrix.map(QPointF(1, 1))),
        QVector2D(textureMatrix.map(QPointF(0, 1))),
    };

    // The model is in logical pixels and the projection is over device ones, so
    // this is the one place the scale factor of the output is applied -- and
    // the only reason a Flake's radius means the same thing on every display.
    const qreal scale = viewport.scale();
    const int planes = style == FlakeStyle::Depth ? s_depthPlanes : 1;

    // A Flake outside the region actually being repainted this pass is exactly
    // as invisible as a covered one: nothing under it will show it, whether
    // that is because a window is drawn over it or because nothing here is
    // touching that pixel at all.
    const auto visible = [&](const Flake &flake) {
        return logicalClip.contains(flake.x, flake.y);
    };

    // The whole population goes into one buffer, a plane at a time, so that the
    // planes are ranges of a single upload rather than eight of their own. That
    // takes knowing how long each of them is before anything is written, which
    // is what this first pass over the Flakes is for; the second fills it.
    // A covered Flake is behind a window and is not drawn at all: skipped in
    // both passes, so it costs no vertices rather than invisible ones.
    std::array<int, s_depthPlanes> planeCount{};
    for (const Flake &flake : flakes) {
        if (flake.covered || !visible(flake)) {
            continue;
        }
        ++planeCount[planeOf(flake, planes)];
    }

    std::array<int, s_depthPlanes> planeFirst{};
    std::array<int, s_depthPlanes> cursor{};
    int total = 0;
    for (int plane = 0; plane < planes; ++plane) {
        planeFirst[plane] = total;
        cursor[plane] = total;
        total += planeCount[plane] * s_verticesPerFlake;
    }

    m_vertices.resize(total);
    KWin::GLVertex2D *const vertices = m_vertices.data();

    for (const Flake &flake : flakes) {
        if (flake.covered || !visible(flake)) {
            continue;
        }

        const FlakeSprite sprite = spriteFor(flake, style, tumble);
        const int plane = planeOf(flake, planes);
        writeFlake(vertices + cursor[plane], QPointF(flake.x, flake.y) * scale,
                   sprite.size * scale / 2, sprite, texcoords);
        cursor[plane] += s_verticesPerFlake;
    }

    KWin::ShaderManager *manager = KWin::ShaderManager::instance();
    KWin::GLShader *shader = manager->pushShader(KWin::ShaderTrait::MapTexture
                                                 | KWin::ShaderTrait::Modulate
                                                 | KWin::ShaderTrait::TransformColorspace);
    shader->setUniform(KWin::GLShader::Mat4Uniform::ModelViewProjectionMatrix, viewport.projectionMatrix());
    // The sprites were painted in sRGB; what the output wants them in is the
    // render target's business, and on an HDR one it is not sRGB.
    shader->setColorspaceUniforms(KWin::ColorDescription::sRGB, renderTarget.colorDescription(),
                                  KWin::RenderingIntent::Perceptual);

    // The sprite images are premultiplied, and a modulation that scales all
    // four channels alike leaves them premultiplied.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    // KWin leaves the scissor to whoever is drawing ("It's within the caller's
    // responsibility to enable GL_SCISSOR_TEST" -- GLVertexBuffer::render), so
    // without this the snow goes down over the whole output on every frame,
    // including the frames that repaint a corner of it.
    //
    // That is not merely wasteful, it is the bug it looks like. KWin renders
    // into a buffer it has used before and repaints only what has changed
    // since that buffer was last shown; the rest of it is already right and is
    // left alone. Outside the region, "already right" includes the snow --
    // which is why a frame the snow does not move in can leave it there
    // (ADR-0005) -- and drawing it again lands a second premultiplied `over`
    // on top of the first. One flake blended twice is a brighter flake, and it
    // stays brighter until the next frame that repaints the whole output puts
    // it back. Nothing showed while the only frames between two of the
    // effect's own were the occasional small ones; a pointer KWin draws
    // oversized while it is moved quickly asks for them by the hundred.
    glEnable(GL_SCISSOR_TEST);
    texture->bind();

    // One upload for the whole population, and then a draw over each plane's
    // range of it. Only the opacity differs between the planes, and the uniform
    // it sets is the reason they cannot be one draw (see s_depthPlanes); the
    // vertices have no reason to be uploaded more than once.
    KWin::GLVertexBuffer *vbo = KWin::GLVertexBuffer::streamingBuffer();
    vbo->reset();
    vbo->setVertices(m_vertices);
    vbo->bindArrays();

    // In the render target's own coordinates, which is where the scissor is
    // set; `deviceRegion` itself stays as it is for the cut above.
    const KWinRegion scissor = scissorRegion(renderTarget, deviceRegion);

    for (int plane = 0; plane < planes; ++plane) {
        if (planeCount[plane] == 0) {
            continue;
        }

        // The plane is drawn at the opacity of the depth it is centred on. For
        // every style but `depth` there is one plane and one flat opacity.
        const qreal opacity = flakeOpacity((plane + 0.5) / planes, style);
        shader->setUniform(KWin::GLShader::Vec4Uniform::ModulationConstant,
                           QVector4D(opacity, opacity, opacity, opacity));

        // A scissor rect and a draw per rect of the region, which is what the
        // `true` asks for. One rect on a frame the effect asked for itself,
        // because that one repaints the whole output.
        vbo->draw(scissor, GL_TRIANGLES, planeFirst[plane],
                  planeCount[plane] * s_verticesPerFlake, true);
    }

    vbo->unbindArrays();
    texture->unbind();
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    manager->popShader();
}

} // namespace Snow
