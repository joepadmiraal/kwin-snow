/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "snoweffect.h"

#include "cap.h"
#include "cappainter.h"
#include "catcherregistry.h"
#include "flakepainter.h"
#include "frameclock.h"
#include "snowfallregistry.h"
#include "suspension.h"

#include <QMatrix4x4>

#include <core/output.h>
#include <core/renderviewport.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <scene/scene.h>

#include <algorithm>

namespace Snow
{

SnowEffect::SnowEffect()
{
    // Logged at info so a default-configured compositor shows it without any
    // QT_LOGGING_RULES tweaking; this is the signal the dev loop watches for.
    qCInfo(KWIN_EFFECT_SNOW) << "Snow effect loaded, built against KWin"
                             << KWIN_PLUGIN_VERSION_STRING;

    // Before the registries rather than through reconfigure() afterwards: a
    // Snowfall fills itself the moment it is built, and filling it to the
    // default density and then growing it to the configured one would make
    // switching the effect on at density 10 take three seconds to look right.
    m_settings = configuredSettings();
    qCDebug(KWIN_EFFECT_SNOW).noquote() << "Snow configured --" << describeSettings(m_settings);

    // Built after those lines so the first thing in the log is the effect, and
    // the Catchers it finds in the session it was switched on into follow it.
    m_catchers = std::make_unique<CatcherRegistry>();
    m_snowfalls = std::make_unique<SnowfallRegistry>(m_settings);
    m_flakePainter = std::make_unique<FlakePainter>();
    m_capPainter = std::make_unique<CapPainter>();

    m_frameClock = std::make_unique<FrameClock>(m_settings.frameRateCap);

    m_suspension = std::make_unique<Suspension>(m_settings.season());
    connect(m_suspension.get(), &Suspension::changed, this, &SnowEffect::suspensionChanged);

    // Starts the snow if there is any reason to: switching the effect on into a
    // locked session, over a fullscreen window or in July costs nothing at all.
    // Out of season it also empties the sky the Snowfalls just filled.
    suspensionChanged();
}

SnowEffect::~SnowEffect()
{
    qCInfo(KWIN_EFFECT_SNOW) << "Snow effect unloaded";
}

void SnowEffect::reconfigure(ReconfigureFlags)
{
    m_settings = configuredSettings();

    // The Snowfalls take a copy each; the Catchers are handed this one by
    // reference on every frame. Nothing is reset on the way down -- see the
    // header for the three changes that have to melt rather than snap, and for
    // where each of them lives.
    m_snowfalls->setSettings(m_settings);

    // A season switched on, off or moved applies now rather than at the next
    // boundary; whatever it changes arrives through suspensionChanged().
    m_suspension->setSeason(m_settings.season());

    // The frame rate cap is the one knob that is not read once a frame, so it
    // is the one that has to be pushed.
    updateFrameClock();

    qCDebug(KWIN_EFFECT_SNOW).noquote() << "Snow reconfigured --" << describeSettings(m_settings);
}

namespace
{

std::chrono::milliseconds monotonicMilliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(Snow::FramePacer::Clock::now().time_since_epoch());
}

template<typename EffectsHandler>
void chainPrePaintScreen(EffectsHandler *handler, KWin::ScreenPrePaintData &data,
                         std::chrono::milliseconds presentTime)
{
    if constexpr (requires(EffectsHandler *h, KWin::ScreenPrePaintData &d, std::chrono::milliseconds t) {
                      h->prePaintScreen(d, t);
                  }) {
        handler->prePaintScreen(data, presentTime);
    } else {
        handler->prePaintScreen(data);
    }
}

/**
 * What a frame painted with @a mask over @a region may actually put on screen,
 * in device pixels.
 *
 * Normally that is the region itself: KWin repaints what has changed since the
 * buffer it is drawing into was last shown, and everything outside it is
 * already right in that buffer and must be left alone (FlakePainter's scissor
 * is where what happens otherwise is written down).
 *
 * A transformed screen -- Overview and the like -- is not painted through the
 * damage region at all, and the region KWin hands over then says nothing about
 * where the output ends up on screen. The whole render target is the honest
 * answer there, and clipping to it is the no-op it should be.
 */
KWinRegion paintRegion(const KWin::RenderViewport &viewport, int mask, const KWinRegion &region)
{
#ifdef SNOW_KWIN_LEGACY_API
    // Before 6.6 the region is in global logical pixels and the scissor wants
    // device ones, which is the mapping KWin's own item renderer does on it.
    // A transformed screen is handed an infinite region, which does not map.
    if (mask & KWin::Scene::PAINT_SCREEN_TRANSFORMED) {
        return QRegion(viewport.mapToRenderTarget(viewport.renderRect()).toAlignedRect());
    }
    return viewport.mapToRenderTarget(region);
#else
    if (mask & KWin::Scene::PAINT_SCREEN_TRANSFORMED) {
        return KWinRegion(viewport.deviceRect());
    }
    return region;
#endif
}

/**
 * Whether @a data is a frame that goes to the display, as opposed to an
 * offscreen render of the same output.
 *
 * KWin 6.7 renders a PipeWire screencast, a screenshot and the colour picker
 * by running a SceneView of their own through the whole effect chain, with
 * `data.screen` the output being captured -- indistinguishable from the
 * display's own frame except that only the compositor hands over an
 * OutputFrame. Treating those as frames of the output let a screencast claim
 * the step the display was due, so the display's next frame was one the snow
 * had moved in without being repainted for it.
 *
 * A KWin without `ScreenPrePaintData::frame` has no way to tell, and every
 * pass is taken to be the display's, which is what it always was.
 */
template<typename PrePaintData>
bool isDisplayFrame(const PrePaintData &data)
{
    if constexpr (requires(const PrePaintData &d) { d.frame; }) {
        return data.frame != nullptr;
    } else {
        return true;
    }
}

/** Whether @a output has a desktop window, whose paint is where the wallpaper goes down. */
bool hasDesktopWindow(const KWinOutput *output)
{
    const QList<KWin::EffectWindow *> windows = KWin::effects->stackingOrder();
    return std::any_of(windows.begin(), windows.end(), [output](const KWin::EffectWindow *window) {
        return window->isDesktop() && window->screen() == output;
    });
}

#ifndef SNOW_KWIN_LEGACY_API
template<typename EffectsHandler>
void chainPrePaintWindow(EffectsHandler *handler, KWin::RenderView *view, KWin::EffectWindow *window,
                         KWin::WindowPrePaintData &data, std::chrono::milliseconds presentTime)
{
    if constexpr (requires(EffectsHandler *h, KWin::RenderView *v, KWin::EffectWindow *w,
                           KWin::WindowPrePaintData &d, std::chrono::milliseconds t) {
                      h->prePaintWindow(v, w, d, t);
                  }) {
        handler->prePaintWindow(view, window, data, presentTime);
    } else {
        handler->prePaintWindow(view, window, data);
    }
}
#endif

} // namespace

void SnowEffect::prePaintScreen(KWin::ScreenPrePaintData &data, std::chrono::milliseconds presentTime)
{
    // Which output this frame is for, for the Caps drawn inside it and for the
    // schedule it belongs to: neither paintWindow nor postPaintScreen is told.
    m_paintedOutput = data.screen;

    // Asked once, because asking is claiming (FrameClock::isDue), and handed to
    // the probe so that a frame the snow did not move in can be told apart from
    // one it was never given.
    m_translucentWindows = 0;
    m_groundCapDrawn = false;

    m_offscreenPass = !isDisplayFrame(data);
    if (m_offscreenPass) {
        // A screencast or screenshot of this output: drawn where the snow
        // stands, never stepped, and never asked of the clock, because asking
        // is claiming and the display would lose the step to it. Its buffer
        // only ever sees its own passes, so nothing it holds of the snow can be
        // trusted to be current -- the whole output, every time.
        data.paint += data.screen->geometry();
        chainPrePaintScreen(KWin::effects, data, presentTime);
        return;
    }

    const bool due = m_frameClock->isDue(data.screen, FramePacer::Clock::now());
    m_probe.beginFrame(data.screen, due, presentTime, m_settings.frameRateCap);

    if (!due) {
        // Not a frame the snow moves in, for either of two reasons.
        //
        // The clock is stopped: a suspension that leaves the snow on screen,
        // and somebody else is repainting. Stepping then would move the snow on
        // by one frame every time a clock in a Panel ticks over, which is a
        // twitch rather than an animation.
        //
        // Or the clock is running and this frame is not one of its: something
        // else is painting the desktop faster than the cap -- a window being
        // dragged, a video -- and those frames repaint only what that something
        // damaged. The snow rides along in them, drawn where it stands; moving
        // it would draw every Flake in its new place and leave the pixels of
        // its old one, which are outside the damage, standing until something
        // repaints them. That is the trail a dragged window pulls behind it,
        // and not stepping here is what there is instead of asking for the
        // whole screen to be repainted at somebody else's frame rate.
        // A Cap can still be standing outside its own Catcher's geometry on a
        // frame like this: above a Panel's top edge, above the ground's. That
        // strip is nobody else's to ask for -- it is not inside any window's
        // own frame, so nothing but this effect knows it has to stay current
        // -- and skipping it here is what used to leave it to a buffer as old
        // as the last frame that happened to repaint the whole output. Small
        // and cheap, unlike the full-output repaint below: this is the one
        // piece of that repaint a frame like this still owes.
        data.paint += capHeadroomRegion(data.screen);

        m_probe.requested(data.paint);
        chainPrePaintScreen(KWin::effects, data, presentTime);
        return;
    }

    // KWin renders each output separately and calls this once per output per
    // frame, with that output's own present time -- which is exactly the shape
    // the per-output simulation wants (spec: Rendering).
    //
    // The Catchers this output's Flakes can land on, which is not all of them:
    // landing lines are global, so the ground of a monitor standing above this
    // one runs straight across the top of it and would catch the whole snowfall
    // in the first pixel row (CatcherRegistry::catchersFor). A window still
    // goes in whole, so one straddling two outputs catches over all of its top
    // edge.
    const qreal delta = m_snowfalls->advance(data.screen, presentTime, m_catchers->catchersFor(data.screen));

    // Settle after the landing, not before: the snow that just arrived is part
    // of the pile that relaxes, which is what stops a heavy frame leaving a
    // spike standing for a frame before it settles.
    //
    // What a quickly moved window threw off goes back into this output's air,
    // and starts falling on the next step.
    const QList<ShedSnow> shed = m_catchers->settle(data.screen, delta, m_settings);
    if (!shed.isEmpty()) {
        if (Snowfall *snowfall = m_snowfalls->snowfallFor(data.screen)) {
            snowfall->shed(shed);
        }
    }

    // Everything above this line is the simulation, and everything the frame
    // costs after it is the repaint the line below asks for.
    m_probe.simulated();

    // The snow has moved, so the whole output has to be repainted for it: a
    // Flake can be anywhere, and the pixels it was drawn in last frame are
    // nowhere anything else reports as damaged. This is the same full repaint
    // the FrameClock asked for, said again in the frame itself -- which is what
    // makes a frame the snow rides along with as complete as one of its own.
    data.paint += data.screen->geometry();

    m_probe.requested(data.paint);
    chainPrePaintScreen(KWin::effects, data, presentTime);
}

void SnowEffect::prePaintScreen(KWin::ScreenPrePaintData &data)
{
    prePaintScreen(data, monotonicMilliseconds());
}

SnowEffect::PaintResult SnowEffect::paintScreen(const KWin::RenderTarget &renderTarget,
                                                const KWin::RenderViewport &viewport, int mask,
                                                const KWinRegion &region, KWinOutput *screen)
{
    // The ground Catcher is per output, and its Cap goes down in paintWindow,
    // which is not told which output it is painting; prePaintScreen kept it.
    m_groundCapPending = true;

    // Flakes that stay behind windows go down in paintWindow too, right after
    // the wallpaper. With no desktop window there is no such moment, and they
    // are drawn in front instead: snow in the wrong layer beats an effect that
    // silently shows nothing (ADR-0003). Asked up front rather than by whether
    // the moment came, because it also does not come when windows cover the
    // whole desktop, and then the Flakes are rightly not seen.
    m_flakesBehindPending = !m_settings.flakesInFrontOfWindows && hasDesktopWindow(screen);
    const bool flakesInFront = !m_flakesBehindPending;

    // What this frame may put on screen, which every draw below clips itself
    // to. Kept rather than passed because the Caps go down inside the call
    // below, and paintWindow is handed a region of the window's own.
    m_paintedRegion = paintRegion(viewport, mask, region);

    // What KWin settled on repainting, which is neither what the effect asked
    // for in prePaintScreen nor in the same coordinates -- and is what both
    // painters scissor to, a draw per rect of it.
    if (!m_offscreenPass) {
        m_probe.painted(m_paintedRegion);
    }

    // Everything else first: by default the Flakes go over the whole window
    // stack (ADR-0003). The Caps are drawn from inside this call, each in its
    // own Catcher's pass, and so are Flakes that stay behind windows.
    //
    // KWin 6.8 marks paintScreen() [[nodiscard]] and uses the return value to
    // detect GPU resets: if a downstream effect reports failure the frame is
    // being discarded and drawing into it would be wasted work (and might leave
    // GL state dirty).
#ifdef SNOW_KWIN_PAINT_RETURNS_BOOL
    if (!KWin::effects->paintScreen(renderTarget, viewport, mask, region, screen)) {
        return false;
    }
#else
    KWin::effects->paintScreen(renderTarget, viewport, mask, region, screen);
#endif

    if (flakesInFront) {
        paintFlakes(renderTarget, viewport, screen);
    }
    // Not left standing for a paintWindow outside any screen's frame.
    m_flakesBehindPending = false;

#ifdef SNOW_KWIN_PAINT_RETURNS_BOOL
    return true;
#endif
}

void SnowEffect::paintFlakes(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                             KWinOutput *output)
{
    // The Flakes of this output and no others. A Flake belongs to one Snowfall
    // for the whole of its life and never crosses to another (spec: Rendering),
    // so there is nothing here to clip by output.
    if (Snowfall *snowfall = m_snowfalls->snowfallFor(output)) {
        m_flakePainter->paint(renderTarget, viewport, snowfall->flakes(),
                              m_settings.flakeStyle, m_settings.tumbleFlakes, m_paintedRegion);
    }
}

void SnowEffect::keepCapUnoccluded(KWin::EffectWindow *w, KWin::WindowPrePaintData &data)
{
    if (cappedCatcher(w)) {
        ++m_translucentWindows;

        // KWin's current WindowPrePaintData no longer exposes a usable region
        // for extending the window's repaint above its frame. The full-output
        // repaint requested by the frame clock keeps the Cap visible; marking
        // the window translucent still prevents it from being treated as an
        // opaque occluder (see ADR-0005).
        data.setTranslucent();
    }
}

#ifdef SNOW_KWIN_LEGACY_API
void SnowEffect::prePaintWindow(KWin::EffectWindow *w, KWin::WindowPrePaintData &data,
                                std::chrono::milliseconds presentTime)
{
    keepCapUnoccluded(w, data);
    KWin::effects->prePaintWindow(w, data, presentTime);
}
#else
void SnowEffect::prePaintWindow(KWin::RenderView *view, KWin::EffectWindow *w,
                                KWin::WindowPrePaintData &data, std::chrono::milliseconds presentTime)
{
    keepCapUnoccluded(w, data);
    chainPrePaintWindow(KWin::effects, view, w, data, presentTime);
}

void SnowEffect::prePaintWindow(KWin::RenderView *view, KWin::EffectWindow *w, KWin::WindowPrePaintData &data)
{
    prePaintWindow(view, w, data, monotonicMilliseconds());
}
#endif

#ifdef SNOW_KWIN_LEGACY_API
void SnowEffect::paintWindow(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                             KWin::EffectWindow *w, int mask, QRegion region,
                             KWin::WindowPaintData &data)
#else
SnowEffect::PaintResult SnowEffect::paintWindow(const KWin::RenderTarget &renderTarget,
                                                const KWin::RenderViewport &viewport,
                                                KWin::EffectWindow *w, int mask, const KWinRegion &region,
                                                KWin::WindowPaintData &data)
#endif
{
#ifdef SNOW_KWIN_PAINT_RETURNS_BOOL
    if (!KWin::effects->paintWindow(renderTarget, viewport, w, mask, region, data)) {
        return false;
    }
#else
    KWin::effects->paintWindow(renderTarget, viewport, w, mask, region, data);
#endif

    // The ground's Cap lies on the desktop: over the wallpaper and under every
    // window. The wallpaper is itself a window -- plasmashell's desktop window,
    // at the bottom of the stack -- so the moment just after it is painted is
    // the only point in a frame that is both. A session with no desktop window
    // has no wallpaper either and draws no ground Cap (ADR-0003).
    if (m_groundCapPending && w->isDesktop()) {
        m_groundCapPending = false;
        if (const Catcher *ground = cappedGround()) {
            m_groundCapDrawn = true;
            m_capPainter->paint(renderTarget, viewport, viewport.projectionMatrix(), *ground, m_settings, 1.0,
                                m_paintedRegion);
        }
    }

    // The same moment, for the same reason, and over the ground's Cap as they
    // are when drawn in front. This output's own desktop window only: another
    // one's, painted first in a transformed frame, would have this output's
    // wallpaper go down over the snow.
    if (m_flakesBehindPending && w->isDesktop() && w->screen() == m_paintedOutput) {
        m_flakesBehindPending = false;
        paintFlakes(renderTarget, viewport, m_paintedOutput);
    }

    if (const Catcher *catcher = cappedCatcher(w)) {
        // After the window, so the band's underlap covers the top of the frame
        // rather than showing a hairline of titlebar through it. Folding the
        // window's own paint transform into the projection is what carries a
        // Cap along with a window some effect below is moving or fading.
        m_capPainter->paint(renderTarget, viewport,
                            viewport.projectionMatrix() * data.toMatrix(viewport.scale()),
                            *catcher, m_settings, data.opacity(), m_paintedRegion);
    }

#ifdef SNOW_KWIN_PAINT_RETURNS_BOOL
    return true;
#endif
}

const Catcher *SnowEffect::cappedCatcher(KWin::EffectWindow *window) const
{
    const Catcher *catcher = m_catchers->catcherFor(window);
    if (!catcher) {
        return nullptr;
    }

    // An auto-hidden Panel keeps its geometry as well as its Snowline: KWin
    // marks the window hidden and leaves frameGeometry exactly where it was, so
    // there is no move to notice and the Cap has to be suppressed by asking.
    if (window->isHidden()) {
        return nullptr;
    }

    return capIsVisible(catcher->snowline()) ? catcher : nullptr;
}

const Catcher *SnowEffect::cappedGround() const
{
    const Catcher *ground = m_catchers->ground(m_paintedOutput);
    if (!ground) {
        return nullptr;
    }
    return capIsVisible(ground->snowline()) ? ground : nullptr;
}

KWinRegion SnowEffect::capHeadroomRegion(KWinOutput *output) const
{
    KWinRegion region;

    for (const Catcher *catcher : m_catchers->catchersFor(output)) {
        // The same two questions cappedCatcher() and cappedGround() ask of a
        // window at paint time, asked here of every Catcher on the output
        // instead: an auto-hidden Panel or a bare Snowline draws no Cap, so
        // there is no strip above it to protect.
        if (catcher->window() && catcher->window()->isHidden()) {
            continue;
        }
        const Snowline &snowline = catcher->snowline();
        if (!capIsVisible(snowline)) {
            continue;
        }

        // Against the depth the Cap is actually drawn to, which can run ahead
        // of `maxDepth` for a few seconds after it is lowered (capReferenceDepth)
        // -- the same depth CapPainter shades against, so the strip this reaches
        // is never shorter than the Cap actually drawn inside it.
        const qreal headroom = capHeadroom(capReferenceDepth(snowline, m_settings.maxDepth));
        const QRectF geometry = catcher->geometry();
        // Down through the underlap as well, into the Catcher's own top edge.
        // KWin clips a window's paint to its own bounds and skips one whose
        // clipped region is empty (WorkspaceScene::paintSimpleScreen), and
        // the Cap is drawn from inside its window's paint: a strip that lies
        // wholly above the frame -- a window without a shadow, a Panel -- had
        // the background under it repainted and the Cap that stands in it
        // never drawn back, which is a Cap blinking out for the length of one
        // frame every time somebody else repaints.
        const QRectF strip(geometry.left(), geometry.top() - headroom, geometry.width(),
                           headroom + s_capUnderlap);
        region += KWinRect(strip.toAlignedRect());
    }

    return region;
}

void SnowEffect::postPaintScreen()
{
    if (m_offscreenPass) {
        // Not a frame of the output's schedule: spending it would push the
        // display's next step out by a frame the display never showed.
        m_offscreenPass = false;
        KWin::effects->postPaintScreen();
        return;
    }

    // The frame that has just been rendered is what schedules this output's
    // next one, which is how the pacing knows whether it is keeping up
    // (FramePacer) and how a desktop painting faster than the cap for its own
    // reasons costs the effect fewer frames of its own.
    m_frameClock->frameRendered(m_paintedOutput, FramePacer::Clock::now());
    m_probe.marked(m_translucentWindows, m_groundCapDrawn);
    m_probe.endFrame();

    KWin::effects->postPaintScreen();
}

void SnowEffect::updateFrameClock()
{
    // The cap is read here rather than once at load, which is what makes a cap
    // changed in the KCM the cap of the very next frame: reconfigure() runs
    // this too.
    m_frameClock->setFrameRateCap(m_settings.frameRateCap);

    // A running clock asks for the frame the animation starts again from. The
    // Snowlines are exactly as they were left -- nothing here resets them, and
    // nothing stepped them while the snow was stopped; only the season's two
    // edges clear them, in suspensionChanged() -- and the step that
    // frame takes is the clamped one the registry hands out after a gap.
    m_frameClock->setRunning(m_suspension->isAnimated());
}

void SnowEffect::suspensionChanged()
{
    const bool outOfSeason = m_suspension->reason() == SuspensionReason::OutOfSeason;
    if (outOfSeason != m_outOfSeason) {
        m_outOfSeason = outOfSeason;
        m_catchers->clearSnow();
        m_snowfalls->clear();
    }

    updateFrameClock();
}

bool SnowEffect::isActive() const
{
    return m_suspension->isDrawn();
}

int SnowEffect::requestedEffectChainPosition() const
{
    // Snow sits on top of the window stack, above effects that move windows
    // around, so Caps follow their Snow Catcher rather than lagging behind it.
    return 90;
}

} // namespace Snow
