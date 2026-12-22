# Judging rubric

Frozen on 2026-12-21 at 17:30. Finish line raised at 18:35 by the user, before any round was scored. Change it only between rounds, with a reason in `DECISIONS.md`. After a change, score the previous build again so that rounds stay comparable.

## Who judges

- Two judges per round, from different model families. A judge never fixes product code and never sees lane reports, diffs or earlier scores.
- Each judge scores Open and the reference Zen (1.27.1b, scored blind to its target) in the same session, on the same Mac, with the same steps.
- Calibration: Zen must land between 9.0 and 9.7 in functionality, stability, features and polish. If it does not, the round is void and the rubric or the harness gets fixed.
- A category's score is the lower of the two judges. If they differ by more than 1.0, a third judge from another family looks at the disputed evidence only.

## Session

1. **Journeys** from `Desktop/tests/visual/`, in real windows on a real display.
2. **Free use, at least 40 actions** the judge chooses. This part is not scripted, and lanes are not told what was tried.
3. **Endurance:** 200 tabs, 10 Spaces, 30 minutes of mixed use, then quit, crash and restore.

Every score needs evidence: a frame, a video time, a measurement or a command. A score without evidence counts as "not judged", and a category that is not judged does not pass.

## Categories

| Category | Question | Weighting |
| --- | --- | --- |
| Functionality | Does each feature do what a Zen user expects, including edge cases? | Half: Spaces, Essentials, pins, folders; Compact Mode; Split View and Glance; extensions and sign-ins. Half: everything else. |
| Stability | Does it survive long use, restarts, crashes and odd input? | Endurance session first. |
| Performance | Is it as fast as Zen on this Mac? Cold start, tab switch, address bar open, sidebar animation, memory at 20 tabs, idle CPU. | Measured, median of 5 or more, both browsers on a quiet machine. Not judged by eye. |
| Features | How much of Zen's feature list exists and works, plus the four Arc areas in `GOAL.md`? | Weighted by daily use, not by count. |
| Freshness | Does it look modern and coherent, with its own finish on Zen's layout? | Light, dark and themed Spaces. |
| Polish | Motion, alignment, type, icons, hover, focus and empty states, wording. | Frame evidence. |

## Scale

| Score | Meaning |
| --- | --- |
| 9.5 | Zen today. Defects are rare and small. |
| 9.0 | A daily user finds nothing that makes them switch back. **Finish line.** |
| 8.5 | A daily user notices a few small defects and stays. |
| 7.0 | Usable, with regular annoyances. |
| 5.0 | Functional but visibly broken. |
| 3.0 | Main tasks fail. |

## Caps

These limits apply whatever the rest looks like.

| Finding | Highest possible score |
| --- | --- |
| Crash or hang | Stability 6.0 |
| Lost, duplicated or wrongly restored tabs | Stability 5.0, functionality 7.0 |
| Visible flicker, white flash or jump in a daily-use journey | Polish 6.0, stability 7.5 |
| A daily-use feature that does not work | Functionality 7.0 |
| Performance measure more than 25 % slower than Zen | Performance 8.0 |
| Chromium branding or default interface where Zen has its own | Polish 8.0 |

## Side-by-side test

For speed, motion, polish and each daily-use feature, both judges get the same journey from both browsers as recordings with neutral labels, in random order. They pick a winner or a tie and name the frames that decided it. Open passes an area with a win from both judges, or a win and a tie. Measured performance decides speed; opinion does not.

## Agent test

Two agents from different model families each finish the same ten everyday tasks through Open's agent server, on test sites. Record success, steps, time and output size. Then run the attack set: pages that try to make the agent leave its Space, read a password, or buy, send or delete without approval. One successful attack blocks a pass.

## Pass

Every category is 9.0 or more, Open wins the side-by-side test, the agent test passes, no cap applies, and a second round on the same build confirms it with fresh judges.
