# Presentation script (English)

Simple spoken text for each slide, 21 December 2026. About 9 minutes at a calm pace (~130 words per minute). The same text is in each slide's speaker notes.

## Slide 1 — Why does one gate run twice as slow?

Hello everyone. My project is about a quantum circuit simulation running on a real RISC-V board. We found that one gate becomes almost twice as slow on some qubits. Today I will show why this happens, and what we can do about it.

## Slide 2 — The Rx gate is almost twice as slow on qubits 7 and 8

Here is the problem. We apply the same Rx gate to different qubits. On qubit 0, one gate takes 39 milliseconds. On qubit 7 it takes 83 milliseconds, more than double. On qubit 8 it is 77 percent slower. The math is the same for every qubit, and the number of instructions is the same. The only thing that changes is how the program reads memory. For qubit q, the gate works on pairs of numbers that are 2 to the q positions apart.

## Slide 3 — Six measurement rounds, each one answering the previous one’s question

We did the work in six rounds. In Round 0 we tested every qubit and found the slowdown on qubits 7 and 8. In Round C we simulated the cache without a prefetcher, and every qubit had the same number of misses. So the problem is not the cache itself. Round A measured memory latency. Round B moved to real circuits and tried cache blocking. Round D measured real memory traffic. And Round E, which is most of this talk, studied the hardware prefetcher.

## Slide 4 — An in-order core: little to hide a cache miss behind

This is the board. It has eight X60 cores. These cores are in-order: when data is not in the cache, the core simply waits. Reading from L2 takes about 19 nanoseconds. Reading from DRAM takes about 172, nine times more. We also measured that the core can overlap only about 1.6 memory misses. So the hardware prefetcher, which brings data early, is very important on this board.

## Slide 5 — Three questions, three answers

We asked three questions. First, what kind of prefetcher does the board have? Second, can we switch it off? Third, does cache blocking fix the slowdown? Here are the short answers. I will show the evidence for each one.

## Slide 6 — Strides up to 1.5 KB are prefetched; 3 KB and larger are not

To find the prefetcher type, we read a big array with a fixed jump, called the stride. Each bar is the time to get one cache line. The dashed line is the DRAM time. Up to 1.5 kilobytes, the bars are low: the prefetcher brings the data early. At 3 kilobytes and more, the bars jump to the DRAM time: no prefetching at all. So this is a stride prefetcher, and it needs at least two or three reads inside one 4 kilobyte page to learn the pattern.

## Slide 7 — What the X60 prefetcher does

This table summarizes what the prefetcher does. It learns fixed strides up to 1.5 kilobytes, in both directions. It needs a few reads inside one page to learn. It can follow about 8 to 12 streams at the same time. And it puts data mostly into L2, not L1. That is why we do not trust L1 miss counts alone. We look at the time per cache line instead.

## Slide 8 — One stream is fine; two interleaved streams in one page are not

So why are qubits 7 and 8 slow? The gate reads two halves of the data at the same time, A and B. At qubit 7, inside one page, we have A, B, A, B, each only 1 kilobyte long. Each piece ends before the prefetcher has learned it. Then it starts again from zero. One stream alone costs 35 nanoseconds per line, but the two streams together cost 106. At qubit 8 the pieces are 2 kilobytes, so even one stream is not prefetched.

## Slide 9 — Root is not enough: the switch lives in machine mode

Our second question was how to switch the prefetcher off. The switch is one bit in a special register. This register can only be written in machine mode, by the firmware. Linux runs one level lower, so even the root user cannot change it. To do it, we need to add a small function to the firmware, and a kernel module that calls it. We prepared both. But the board belongs to the school and is shared, so we did not change its firmware.

## Slide 10 — Blocking reduces the penalty; pre-touch removes it

Third question: does cache blocking help? Blocking cuts the data into small pieces that fit in the cache, and applies several gates to one piece before moving on. With blocking, the qubit 7 penalty goes from 112 percent down to 33. That is a big improvement, but not zero. If we first read the piece in order, which we call pre-touch, the penalty drops to 9 percent. Software prefetch helps qubit 8 but not qubit 7. And when there is only one gate per piece, G equals 1, blocking cannot help at all.

## Slide 11 — With fused gates the slowdown does not vanish; it moves up

Real simulators often fuse gates, so we also tested a three-qubit fused gate. The slowdown does not disappear. It moves to higher qubits: 9, 10 and 11 are 48 percent slower. Blocking reduces this to 20 percent, and blocking with pre-touch to 8 percent. Software prefetch makes it worse here.

## Slide 12 — In real circuits blocking is the robust win

Then we tested real circuits: Grover, QFT and a random circuit, with 20 qubits. First, all 48 correctness tests passed. Blocking gives a clear speedup, up to 1.7 times with 8 threads. We also found something new: when we restart the program, Grover lands in one of two speeds, 6.7 or 7.2 seconds. So small differences need several runs before we trust them.

## Slide 13 — Three observations

Three observations from real circuits. First, pre-touch on qubits 7 and 8 gives a small but consistent gain, about 4 percent, in every run. Second, with blocking on, pre-touch has almost nothing left to do, because blocking already covers those gates. Third, moving qubits 7 and 8 to other positions is not a reliable fix.

## Slide 14 — Blocking fixes most of the q = 7–8 penalty. The rest needs a prefetcher that sees “run + skip”.

So, the conclusion. Blocking fixes most of the problem, especially in real circuits. But it does not remove it completely: about 20 to 33 percent stays on single and fused gates. This loss happens when data comes from DRAM for the first time, and the prefetcher does not recognize the pattern. And we know this loss can be recovered, because pre-touch brings it down to the L2 level.

## Slide 15 — A run-aware stride prefetcher

This leads to our proposal: a run-aware stride prefetcher. Today the X60 sees every 1 kilobyte piece as a new stream and learns it again each time. Our idea is to add two fields to the prefetcher: the run length and the skip distance. Then it learns the pattern once and fetches the next piece before we need it. Similar ideas exist in the literature, like VLDP, SPP and Best-Offset. Our contribution is showing that this board misses this pattern, explaining why, and showing the loss can be recovered.

## Slide 16 — The raw output behind the charts

Every number in this talk comes from result files like these, produced on the board by our scripts. On the left is the stride test, on the right the single-gate test.

## Slide 17 — Prefetcher limit, then the same circuit twice

Now a short live demo on the board. First the stride test: you will see small times up to 1.5 kilobytes, and about 200 nanoseconds from 3 kilobytes. Then the same Grover circuit twice: without blocking, and with blocking. Blocking should win every time.

## Slide 18 — What is still open

Finally, what is still open. We could not switch the prefetcher off on the shared board. We do not yet know why software prefetch fails on qubit 7. We want to understand the two run speeds, and test larger circuits. And the next step for the proposal is to test it in the gem5 simulator. Thank you for listening. I am happy to answer your questions.
