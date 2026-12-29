# Predictions for the q7 and q8 tests (stage2c)

Written on 2026-12-29, before the measurement.

**Hypothesis.** The prefetcher tracks 8 KiB regions. A gate on q7 or q8 starts a new block inside the
same region, and this disturbs the tracking.

**Rival explanation.** Blocks that are far apart are fast for another reason, for example because
fewer cache lines around them are used.

Known from stage2b (loads only, one thread, ns per cache line):

| Pattern | Blocks follow directly | Blocks 8 KiB apart |
|---|---|---|
| q7 (1 KiB streams) | 91 | 41 |
| q8 (2 KiB streams) | 72 | 32 |

| Test | Hypothesis | Rival explanation | Decided by |
|---|---|---|---|
| `order`, all blocks read, hop >= 8 KiB, window 1 MiB | q7 near 41, q8 near 32 | q7 near 91, q8 near 72 | midpoints 66 and 52 |
| `period`, 5 to 7 KiB against 8 KiB and more | slow below 8 KiB, fast from 8 KiB on | gradual change | position of the largest drop |
| `position` | extra time in the first lines after a jump | extra time spread over the block | share of the extra time in the first half |
| `gate`, hop >= 8 KiB, window 1 MiB | q7 and q8 become faster | no gain | difference from hop 0 |

Controls: q9 at start offset 4 KiB already enters a new region with every block, so its time should
not improve with a larger hop. If it gets slower, that is the cost of hopping itself.

A small window returns to the same region soon. If the prefetcher still remembers the region then,
the gain should be smaller at 64 KiB than at 1 MiB.

No prediction is made for `streams` and `offset`; these tests are exploratory.
