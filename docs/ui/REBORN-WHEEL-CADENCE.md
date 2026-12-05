# Wheel cadence: how fast a spin is (Y2Linux #64, Y2Reborn #256)

Recorded 2026-12-05 on the developer's player (Beta 9.3.56): `cat /dev/input/event3` over SSH while
spinning in Songs, 465 detents in 22 spins of four or more, replayed offline through `WheelCadence`.

## What the click wheel sends

- The APT32F scans every **10.2 ms**. Detent gaps are whole multiples of it: 30.7, 40.9, 51.1, 61.3,
  71.5, 81.8 ms and so on.
- The shortest gap is **3 scans, 30.7 ms**, and it is also the most common one. Above about 33 detents
  a second a faster hand gives no faster detents.
- A fast spin has a **100–200 ms hitch every 3 to 5 detents**, in every recorded fast spin. Example
  (ms): `51 51 61 102 71 153 51 51 71 51 51 71 51 122 30 30 71 30 30 71 30 153 30 61 30 40`.
- Only the KEY_UP/KEY_DOWN codes came (the driver's PAGEUP/PAGEDOWN codes never).

## Why the hard Letters Start levels failed

9.3.54 to 9.3.56 smoothed the gaps (`interval = (interval * 3 + gap) / 4`). The hitches kept that
average at 55–65 ms on a flat-out spin, so a gate near or under it (Firm 60 ms, Harder 52, Hardest 45)
came late or never: of the 11 long fast spins, Firm came at detent 7 to 17, Harder never in 5,
Hardest never in 6. Spinning harder cannot help (the wheel's 30.7 ms floor). This is the #64 report
on Firm: "never activates no matter how insanely fast I scroll"; a restart that is fast from its
first detent seeds a low average, so it worked.

## What else was too fast

- **Letters:** in letter mode every detent was a letter. At Normal one fast 1–1.5 s spin jumped 20
  to 37 letters, the whole alphabet.
- **Rows:** two rows per detent at any average under 110 ms, so a quick spin meant for rows moved 45
  rows for 32 detents.

## The rule since then

- **Speed** is the median of the rotation's last five gaps (of an even count the slower middle
  one). The hitches drop out.
- **Letters Start**, 13 levels (median at most, detents at least), each limit between two scan
  steps. "Reached" counts the 22 recorded spins of four or more detents (11 of them long and fast,
  the rest short or meant for rows):

  | Level   | Gate      | Reached | First letter (detent) on the long fast spins |
  |---------|-----------|---------|----------------------------------------------|
  | Easiest | 97 ms, 4  | 22      | 4                                            |
  | -5      | 87 ms, 4  | 22      | 4                                            |
  | -4      | 87 ms, 5  | 21      | 5                                            |
  | -3      | 77 ms, 5  | 19      | 5                                            |
  | -2      | 66 ms, 5  | 19      | 5–6                                          |
  | -1      | 66 ms, 6  | 19      | 6                                            |
  | Normal  | 56 ms, 6  | 17      | 6–11                                         |
  | +1      | 56 ms, 7  | 17      | 7–13                                         |
  | +2      | 56 ms, 8  | 12      | 8–13                                         |
  | +3      | 46 ms, 8  | 11      | 8–29                                         |
  | +4      | 46 ms, 10 | 11      | 10–29                                        |
  | +5      | 46 ms, 12 | 10      | 12–29                                        |
  | Hardest | 36 ms, 12 | 8       | 12–22, only flat-out spins                   |

  No spin meant for rows reaches Normal or harder. The seven levels of 9.3.54 to 9.3.56 are saved
  as `letters_start` 0 to 6 and read as level `2 * letters_start` (Firm, 4, is +2); a level is
  saved as half of it there too (odd levels also in `letters_start_odd`), so an older version
  after Restore Previous System reads a nearby level.
- **Two rows per detent** only under 66 ms (`WHEEL_DOUBLE_STEP_US`); a careful pace is one row each.
- **Letter pace:** a letter follows the last one the same way after 150 ms at the earliest
  (`LETTER_PACE`, about seven a second). The detents between keep the letter up. Turning back jumps
  at once, and a slow turn (over 150 ms a detent) is still one letter per detent. A recorded fast
  spin now crosses 7 to 10 letters instead of the alphabet.

Device test: `rebornctl fast-scroll [LEVEL] [STAY_MS] [FOCUS]` sets the level (and puts the focus on a
row) and answers with the focus; the recorded spins are replayed into `/dev/input/event3` at their
timing.

To record again: `ssh … root@<player> 'timeout 120 cat /dev/input/event3' > spins.bin`; the records
are `<IIHHi` (seconds, microseconds, type, code, value), a detent is EV_KEY value 1 of codes
103/104/108/109.
