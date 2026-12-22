/*
    SPDX-FileCopyrightText: 2026 Joep Admiraal <joep@groovytunes.nl>
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#pragma once

#include "frameprobe.h"
#include "settings.h"
#include "snowlogging.h"

#include "kwincompat.h"

#ifndef SNOW_KWIN_LEGACY_API
#include <core/region.h>
#endif
#include <effect/effect.h>

#include <chrono>
#include <memory>

namespace Snow
{

class CapPainter;
class Catcher;
class CatcherRegistry;
class FlakePainter;
class FrameClock;
class SnowfallRegistry;
class Suspension;

/**
 * The Snow effect.
 *
 * The model is complete and so is the drawing of it: Flakes fall over every
 * output, land on the topmost Solid Snow Catcher under them, pile up into that
 * Catcher's Snowline, settle and melt away; the Flakes are drawn in one pass
 * above every window, and every Snowline is drawn as a Cap inside its own
 * Catcher's paint pass, where KWin's back-to-front order provides occlusion for
 * free. See CONTEXT.md for the terms and .scratch/snow-effect/spec.md for the
 * rest.
 *
 * Nothing else on a still desktop asks for a frame, so the effect asks for its
 * own -- and that, rather than anything it draws, is what it costs. The asking
 * is all in one place: the FrameClock, ticking at `frameRateCap` per output and
 * stopped whenever the Suspension says nobody is looking (spec: Behaviour).
 */
class SnowEffect : public KWin::Effect
{
    Q_OBJECT

public:
    /**
     * What paintScreen and paintWindow return: from KWin 6.8 whether the frame
     * was painted, before that nothing (SNOW_KWIN_PAINT_RETURNS_BOOL).
     */
#ifdef SNOW_KWIN_PAINT_RETURNS_BOOL
    using PaintResult = bool;
#else
    using PaintResult = void;
#endif

    SnowEffect();
    ~SnowEffect() override;

    /**
     * Re-read `[Effect-snow]` and push it down, without letting anything snap.
     *
     * KWin calls this on load and whenever the configuration changes, which in
     * practice means somebody pressing Apply in the KCM -- and so means
     * somebody watching the desktop closely at the moment it happens. Nothing
     * here resets or clears anything: a class switched off leaves its Snowlines
     * melting at the accelerated rate rather than losing them, a lowered
     * `maxDepth` leaves deeper snow to melt down to it, and a lowered `density`
     * stops spawning rather than taking Flakes out of the air. Each of the
     * three lives with the thing it changes -- Catcher::settle(),
     * Snowline::deposit(), Snowfall::step() -- because each of them is a rule
     * about that thing rather than about configuration.
     */
    void reconfigure(ReconfigureFlags flags) override;

    /**
     * Steps the Snowfall of the output about to be painted, settles its snow,
     * and says that the whole output has to be repainted for it.
     *
     * Only in the frames the FrameClock is due in, which are the frames this
     * effect asked for and the ones that happen to arrive when it was about to.
     * Every other frame is somebody else's -- a window being dragged, a video,
     * a clock in a Panel -- and repaints only the part of the screen they
     * damaged. The snow in one of those is drawn where it stands: moving it
     * would leave the Flakes it drew last frame standing in the pixels outside
     * that damage, which is the trail a dragged window used to pull along
     * behind it.
     *
     * A suspended effect steps nothing either: the clock skips rather than
     * runs, so the snow resumes exactly where it stopped however long ago that
     * was.
     */
    // KWin 6.6 passes presentTime; newer KWin releases do not. Keep both
    // overloads so the effect builds against either API generation.
#ifdef SNOW_KWIN_PREPAINT_HAS_PRESENT_TIME
    void prePaintScreen(KWin::ScreenPrePaintData &data, std::chrono::milliseconds presentTime) override;
    void prePaintScreen(KWin::ScreenPrePaintData &data);
#else
    void prePaintScreen(KWin::ScreenPrePaintData &data, std::chrono::milliseconds presentTime);
    void prePaintScreen(KWin::ScreenPrePaintData &data) override;
#endif

    /**
     * Draws the Flakes of the output being painted, over everything else --
     * or, with `flakesInFrontOfWindows` off, leaves them to paintWindow() to
     * draw right after the wallpaper (ADR-0003).
     *
     * Here rather than in postPaintScreen(), which is the same point in the
     * frame, because this is the call KWin hands a render target and a viewport
     * to.
     *
     * @a region is in device pixels from KWin 6.6 and in global logical ones
     * before it; paintRegion() turns either into device pixels, which is all
     * anything past this call is handed.
     *
     * From KWin 6.8 this reports whether the frame was painted at all, which is
     * what PaintResult is; before that it returns nothing.
     */
    PaintResult paintScreen(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                            int mask, const KWinRegion &region, KWinOutput *screen) override;

    /**
     * Stops the window about to be painted from claiming to be opaque up to
     * its own top edge.
     *
     * A Cap stands above its window's frame geometry, in a strip KWin has no
     * reason to expect anything in (spec: Rendering). Making room for that
     * strip in what gets *painted* is prePaintScreen()'s job, not this one:
     * WindowPrePaintData's own hook for it, devicePaint, is not read anywhere
     * in KWin 6.6.6 (ADR-0005). This still has to run every frame, due or
     * not, because a window KWin is free to treat as an opaque occluder is one
     * it can skip repainting what is behind -- the Cap it is about to be asked
     * to draw over its own top edge included.
     */
    // KWin before 6.6 hands no RenderView over (SNOW_KWIN_LEGACY_API).
#if defined(SNOW_KWIN_LEGACY_API)
    void prePaintWindow(KWin::EffectWindow *w, KWin::WindowPrePaintData &data,
                        std::chrono::milliseconds presentTime) override;
#elif defined(SNOW_KWIN_PREPAINT_HAS_PRESENT_TIME)
    void prePaintWindow(KWin::RenderView *view, KWin::EffectWindow *w, KWin::WindowPrePaintData &data,
                        std::chrono::milliseconds presentTime) override;
    void prePaintWindow(KWin::RenderView *view, KWin::EffectWindow *w, KWin::WindowPrePaintData &data);
#else
    void prePaintWindow(KWin::RenderView *view, KWin::EffectWindow *w, KWin::WindowPrePaintData &data,
                        std::chrono::milliseconds presentTime);
    void prePaintWindow(KWin::RenderView *view, KWin::EffectWindow *w,
                        KWin::WindowPrePaintData &data) override;
#endif

    /**
     * Draws the Cap of the window being painted, over the window itself.
     *
     * Occlusion comes from the order KWin already paints in: this runs inside
     * each Catcher's own pass, back to front, so a window in front covers the
     * Cap of the one behind it without the effect clipping anything (ADR-0003).
     * The ground's Cap is drawn here too, just after the wallpaper, which is
     * the one point in a frame that is over the desktop and under every window.
     */
#ifdef SNOW_KWIN_LEGACY_API
    void paintWindow(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                     KWin::EffectWindow *w, int mask, QRegion region,
                     KWin::WindowPaintData &data) override;
#else
    PaintResult paintWindow(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                            KWin::EffectWindow *w, int mask, const KWinRegion &region,
                            KWin::WindowPaintData &data) override;
#endif

    /**
     * Reports the frame to the FrameClock of the output it was for, which is
     * what keeps the frame rate at the cap rather than at a beat between the
     * cap and the display.
     */
    void postPaintScreen() override;

    /**
     * Whether the effect is in the frame at all.
     *
     * KWin asks once per frame and leaves an effect that says no out of every
     * call above, which is what "suspends entirely" means for the two reasons
     * that are something else being on screen -- a fullscreen window, a lock
     * screen. It is more than not drawing: an effect that is out of the frame
     * does not block KWin from scanning a fullscreen surface straight out to
     * the display.
     */
    bool isActive() const override;

    int requestedEffectChainPosition() const override;

private:
    /**
     * The part of prePaintWindow() that is the same on every KWin: a window
     * wearing a Cap is marked translucent so KWin does not treat it as an
     * opaque occluder of the Cap's own strip.
     */
    void keepCapUnoccluded(KWin::EffectWindow *w, KWin::WindowPrePaintData &data);

    /**
     * The Catcher whose Cap @a window should be wearing right now, or nullptr
     * when it should be wearing none: it is a Panel that has auto-hidden, or
     * there is not enough snow on it to draw.
     *
     * Deliberately not a question about whether the class is Solid. A class
     * that has just been switched off still has snow on it, and that snow is
     * melting rather than gone (spec: Behaviour) -- so it goes on being drawn
     * until there is none of it left, which takes a second or two.
     */
    const Catcher *cappedCatcher(KWin::EffectWindow *window) const;

    /** The same question for the ground Catcher of the output being painted. */
    const Catcher *cappedGround() const;

    /**
     * The strip above every Catcher of @a output that is wearing a Cap right
     * now, in global logical pixels -- the region prePaintScreen() has to add
     * to what this frame paints so that a Cap standing above its Catcher's own
     * geometry is never left to a stale buffer (see prePaintWindow()).
     *
     * Walked fresh every frame rather than cached: a Snowline's depth changes
     * whether or not this frame is due, so a cached headroom would go stale
     * exactly when a settling pile needs less of it or a growing one needs
     * more.
     */
    KWinRegion capHeadroomRegion(KWinOutput *output) const;

    /** Draw the Flakes of @a output where the frame being painted has got to. */
    void paintFlakes(const KWin::RenderTarget &renderTarget, const KWin::RenderViewport &viewport,
                     KWinOutput *output);

    /**
     * Start, stop or re-pace the clock the animation runs on.
     *
     * Called whenever either of the two things it is a function of moves: the
     * Suspension, and the frame rate cap a reconfigure may have changed.
     */
    void updateFrameClock();

    /**
     * The Suspension has a new answer: clear the snow if the season is what
     * changed, then start or stop the clock.
     *
     * The one place a suspension resets anything (spec: Behaviour). Both edges
     * of the season clear, and for different reasons. Going out of season
     * clears the Snowlines, so that last January's snow is not standing on the
     * first frame in November, and the Flakes with them, since nothing will
     * fall for months. Coming back in clears the Flakes again, because a
     * Snowfall built for an output plugged in over the summer filled itself
     * the moment it was built -- and the season should start as snow beginning
     * to fall, not as a blizzard that was already there. The effect loading out
     * of season counts as going out of it.
     */
    void suspensionChanged();

    std::unique_ptr<CatcherRegistry> m_catchers;
    std::unique_ptr<SnowfallRegistry> m_snowfalls;
    std::unique_ptr<FlakePainter> m_flakePainter;
    std::unique_ptr<CapPainter> m_capPainter;
    std::unique_ptr<Suspension> m_suspension;

    /**
     * The clock the animation runs on: one schedule per output, and the timer
     * whose every tick asks KWin for a frame.
     *
     * Running whenever the snow is falling and stopped whenever it is not, so
     * that "suspended" costs a stopped timer rather than a test inside a frame
     * the effect asked for anyway.
     */
    std::unique_ptr<FrameClock> m_frameClock;

    /** Whether the last answer suspensionChanged() saw was out of season. */
    bool m_outOfSeason = false;

    /**
     * The configuration, as of the last reconfigure().
     *
     * The effect is where it is read and where it is kept; everything that
     * works from it is handed a copy or handed this one by reference, which is
     * why nothing below here has to know that a configuration can change.
     */
    Settings m_settings;

    /** The output whose frame is being painted, for the ground's Cap. */
    KWinOutput *m_paintedOutput = nullptr;
    /**
     * Whether the pass being painted is an offscreen render of the output --
     * a PipeWire screencast, a screenshot, the colour picker -- rather than the
     * frame that goes to the display. Such a pass runs the whole effect chain
     * for the same output, with a buffer of its own, at moments of its own; it
     * neither moves the snow nor counts as a frame of the output's schedule,
     * and it repaints the whole output because its buffer has seen none of the
     * steps taken in the display's frames.
     */
    bool m_offscreenPass = false;
    /** Whether the ground's Cap still has to go down in this frame. */
    bool m_groundCapPending = false;
    /** Whether Flakes that stay behind windows still have to go down in this frame. */
    bool m_flakesBehindPending = false;
    /**
     * How many windows this frame was marked translucent, and whether the
     * ground's Cap was drawn -- for the probe alone.
     *
     * Marking a window translucent takes it out of the occluders, so what it
     * covers is painted rather than culled. That is the one thing this effect
     * changes about a frame that no repaint region records, which is exactly
     * why it is worth counting when a frame costs more than it should.
     */
    int m_translucentWindows = 0;
    bool m_groundCapDrawn = false;
    /**
     * What the frame being painted may put on screen, for the Caps drawn from
     * inside paintWindow. Everything this effect draws is clipped to it; see
     * paintRegion() and FlakePainter's scissor for what happens otherwise.
     */
    KWinRegion m_paintedRegion;

    /**
     * Per-frame timing, for hitches nothing in here accounts for.
     *
     * Inert unless `KWIN_SNOW_PROBE` is set in the compositor's environment, so
     * it is a member rather than something switched in: the cost of carrying it
     * is a bool test per frame, and the cost of not carrying it is a rebuild
     * every time the snow stalls on somebody's desktop.
     */
    FrameProbe m_probe;
};

} // namespace Snow
