# Snow only falls in season

Status: ready-for-agent

A user asked for this:

> Would be awesome if we could make a timer for it. Like turn on November 15th
> and turn off January 15th

The effect stays switched on all year, but it only snows between two dates.
Outside that window it should cost what a locked session costs now, which is
close to nothing.

## Proposal

Add a fourth `SuspensionReason`, `OutOfSeason`, to `src/suspension.{h,cpp}`.
It works like `FullscreenWindow` and `SessionLocked`: the effect leaves the
frame, so `isDrawn()` and `isAnimated()` both return false. It must not work
like `SessionIdle`, which freezes the last frame on screen. Snow that stays
standing for ten months looks broken.

Because it goes through `Suspension::changed` → `SnowEffect::updateFrameClock()`,
the frame timer stops, `isActive()` returns false, and KWin leaves the effect
out of every paint call. The effect also stops blocking direct scanout (see
ticket 08).

### How the date is checked

- **No polling.** Use one single-shot `QTimer` set for the next boundary, the
  start or the end of the season, whichever comes first. When it fires,
  re-evaluate and set it again.
- **Check again whenever the timer may have missed the boundary:**
  - At load, in the constructor, so switching the effect on in July costs
    nothing.
  - In `reconfigure()`, so changed dates apply straight away.
  - After the machine resumes from sleep, and after the wall clock jumps.
    `QTimer` counts monotonic time, so a laptop that sleeps through Jan 15
    would otherwise keep snowing. Rechecking on the idle detector's `resumed`
    signal is probably not enough, because a resume from sleep is not
    necessarily an idle resume. The simple, robust fallback is to also recheck
    once a day at local midnight. Choose one and write down why.
- **Dates are month and day only, with no year, and the window can cross New
  Year.** Nov 15 → Jan 15 is the normal case, so a start later in the year than
  the end means "wraps around". If start equals end, treat it as "all year"
  rather than "never".
- **Use local time** (`QDate::currentDate()`). The season boundary means the
  user's midnight.
- **Check this ordering against the code:** today `currentReason()` tests the
  reasons that take the effect out of the frame before idle. `OutOfSeason`
  also takes the effect out of the frame, so it can go first: it is the reason
  that lasts longest and the most useful one to see in the log.

### Snowlines when the season ends

Clear them when the season ends, or when the effect loads out of season. If
they are kept, last January's snow reappears on the first frame in November.
Clearing them also frees the memory. This is the one place where a suspension
resets something, so say so in the `Suspension` class comment, which currently
promises that nothing is reset.

The Flakes can be cleared or refilled at the start of the season. Either way,
the first snowy frame should look like snow starting to fall, not a full
blizzard appearing at once. Choose one during implementation.

## Configuration

These keys need to be in `spec.md` before the KCM gets them (see ticket 08's
note about not adding keys the spec doesn't define). Proposed, in the
**Advanced** table:

| Key | Type | Default |
| --- | --- | --- |
| `seasonal` | bool | false |
| `seasonStart` | month-day (`MM-DD`) | `11-15` |
| `seasonEnd` | month-day (`MM-DD`) | `01-15` |

`seasonal` defaults to **false**. Someone who has just switched the effect on
in March and sees nothing would read that as a bug, the same "looks broken"
argument ticket 08 used against suspending on battery power.

The KCM needs two date pickers with no year, disabled while `seasonal` is off.
The spec's Behaviour table needs a row: *Outside the configured season → the
effect suspends entirely; Snowlines are cleared.*

## Decisions from triage

1. `seasonal` defaults to **off**.
2. Snowlines are **cleared** at the end of the season, and when the effect
   loads out of season.
3. The boundaries **switch**: the snow starts and stops, with no fade in or
   out.

Part of this ticket is adding the three keys and the Behaviour row to
`spec.md`, before the settings and the KCM.

## Expected cost out of season

While suspended, the costs that remain are the ones a fullscreen or lock
suspension already has today:

- **Window tracking.** `CatcherRegistry` keeps its `windowFrameGeometryChanged`
  connections (`src/catcherregistry.cpp:250`), so each window move or resize
  runs one `refreshWindow()`, as it does today during a lock.
- **The plugin stays loaded.** With the Snowlines cleared, it uses only a few
  hundred KB.

There are no frames, no paint calls and no timer ticks beyond the one
boundary timer (and the daily recheck, if that is the option chosen).

## Verification

- `tests/`: unit-test the season check without the clock: a pure
  `inSeason(QDate today, start, end)` and `nextBoundary(...)`. Cover a window
  that wraps over New Year, one that doesn't, start == end, Feb 29 as a
  boundary and as today, and the boundary days themselves (start is in season,
  end is in season and the day after is out).
- Nested session (`tools/dev.sh`): set the season to exclude today and check
  for `Snow suspended: out of season` and no frames. Set it to include today
  and check that the snow starts without a restart. Toggle `seasonal` in the
  KCM and check that it applies straight away.
- Sleep across a boundary cannot easily be tested in the nested session. Fake
  it with a clock jump if the chosen recheck makes that possible, and say what
  was and wasn't tested.

## Not in scope

- A systemd timer that loads and unloads the effect over D-Bus would cost
  nothing at all, but it lives outside the plugin, is hard to package, and
  fights with the System Settings toggle.
- Hemisphere presets or a "winter by latitude" option.
