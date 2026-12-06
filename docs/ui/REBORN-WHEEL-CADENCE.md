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

## The rule in 9.3.57

Speed was the median of the rotation's last five gaps, which drops the hitches. Letters Start had
13 levels from Easiest (97 ms, 4 detents) to Hardest (36 ms, 12). A letter follows the last one the
same way after 150 ms at the earliest (`LETTER_PACE`), and two rows per detent come only under 66 ms
(`WHEEL_DOUBLE_STEP_US`). The seven levels of 9.3.54 to 9.3.56 are saved as `letters_start` 0 to 6
and read as level `2 * letters_start`; a level is saved as half of it there too (odd levels also in
`letters_start_odd`), so an older version after Restore Previous System reads a nearby level.

## Replayed on a player (2026-12-06)

The spins of 2026-12-05 were gone, so spins were made on the wheel's grid: gaps of whole scans
(10.2 ms) with a 100–200 ms hitch every 3 to 5 detents on a quick spin. Six kinds: careful (8–14 scans
a gap), quick row turns (5–7), brisk turns (4–6), fast spins (3–7, 18–32 detents), flat-out (3–4,
30–55 detents), and spins followed by a turn back or a slow step after 0.25–0.7 s. They were written
into `/dev/input/event3` of a player in Songs at their timing, and the focus read back.

- A host model of `WheelCadence` and the wheel's letter rule gave the same end row for all 468
  replays (13 levels × 36 spins, Letters Stay 0.7 s). Its numbers below are from 150 to 300 spins
  of each kind.
- **The 13 levels acted as about four.** The median always falls on the grid (30.7, 40.9, 51.1 …
  ms), so a gate can only differ at 36, 46, 56 or 66 ms; levels sharing one differ only in detents,
  which a spin hardly notices. Easiest to -1 took every quick row turn as letters, Normal to +2 took
  25–36 % of them, and +3 to +5 took none and 59–67 % of the fast spins.
- **Easiest turned 26 % of careful row-by-row turns into letters** (97 ms is slower than a careful
  turn's quicker gaps).
- **Letter pace:** a flat-out spin of 2–3 s crosses 8 to 14 letters, a fast one 4 to 8. Pace 150
  and 200 ms differ by one letter at most; the hitches set the pace more than the limit does.
- **Letters Stay** works as made: a turn back or a slow step after a spin stays by letter when the
  pause is shorter than Letters Stay (at 0.5 s, pauses of 0.55–0.7 s became rows again).

## The rule since then

- **Speed** is the mean of the middle three of the rotation's last five gaps: the hitch and the
  quickest gap drop out, and the speed lies between grid steps (gaps of 51 and 61 ms in turn are
  54.3 ms), so a level can sit anywhere.
- **Letters Start**, 13 levels spaced to rise evenly, Normal chosen so a quick row turn stays rows
  and a fast spin still gets letters. Per level the share of spins that reach letters, and the
  detent of the first letter on a fast / flat-out spin (model, 300 spins of each kind):

  | Level   | Gate      | Careful | Quick rows | Brisk | Fast | Flat-out | First letter |
  |---------|-----------|---------|------------|-------|------|----------|--------------|
  | Easiest | 80 ms, 4  | 0 %     | 100 %      | 100 % | 100 %| 100 %    | 5 / 5        |
  | -5      | 64 ms, 4  | 0 %     | 91 %       | 100 % | 100 %| 100 %    | 5 / 5        |
  | -4      | 60 ms, 4  | 0 %     | 65 %       | 99 %  | 99 % | 100 %    | 5 / 5        |
  | -3      | 56 ms, 4  | 0 %     | 42 %       | 97 %  | 97 % | 100 %    | 5 / 5        |
  | -2      | 54 ms, 4  | 0 %     | 30 %       | 92 %  | 94 % | 100 %    | 5 / 5        |
  | -1      | 54 ms, 5  | 0 %     | 14 %       | 87 %  | 92 % | 100 %    | 7 / 6        |
  | Normal  | 54 ms, 6  | 0 %     | 7 %        | 81 %  | 91 % | 100 %    | 9 / 7        |
  | +1      | 50 ms, 6  | 0 %     | 0 %        | 58 %  | 81 % | 100 %    | 11 / 7       |
  | +2      | 50 ms, 7  | 0 %     | 0 %        | 52 %  | 79 % | 100 %    | 12 / 8       |
  | +3      | 46 ms, 7  | 0 %     | 0 %        | 25 %  | 62 % | 100 %    | 13 / 8       |
  | +4      | 46 ms, 10 | 0 %     | 0 %        | 14 %  | 52 % | 100 %    | 16 / 11      |
  | +5      | 44 ms, 10 | 0 %     | 0 %        | 3 %   | 34 % | 100 %    | 16 / 11      |
  | Hardest | 36 ms, 10 | 0 %     | 0 %        | 0 %   | 8 %  | 96 %     | 18 / 14      |

  The 9.3.57 Normal (median, 56 ms, 6) took 36 % of quick row turns as letters and 97 % of fast
  spins; this one takes 7 % and 91 %.
- Letter pace (150 ms), two rows per detent under 66 ms and Letters Stay (0.7 s) stay as they were.
  The saved level keeps its number.

Device test: `rebornctl fast-scroll [LEVEL] [STAY_MS] [FOCUS]` sets the level (and puts the focus on a
row) and answers with the focus; the recorded spins are replayed into `/dev/input/event3` at their
timing.

To record again: `ssh … root@<player> 'timeout 120 cat /dev/input/event3' > spins.bin`; the records
are `<IIHHi` (seconds, microseconds, type, code, value), a detent is EV_KEY value 1 of codes
103/104/108/109.
