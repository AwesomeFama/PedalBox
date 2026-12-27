# Pedal Box Optimization Guide

Practical reference for humans and AI agents optimizing Pedal Box circuits or the simulation engine ([src/engine.h](src/engine.h), [src/vec.h](src/vec.h)). Summarizes what the engine already handles automatically, what belongs in per-model netlists, how to benchmark reliably, and dead ends already tested and ruled out.

---

## 1. Engine Architecture at a Glance

- **Method**: Nodal DK method with trapezoidal integration at ~192 kHz internal rate (`over * sampleRate`, or 2× with `twice`).
- **Outer oversampling**: Polyphase Kaiser FIR (`hist`/`lowbuf`/`Filter`) runs once on `Circuit`, stepping one or more `Stage` solvers inside the 192 kHz loop.
- **4-wide SIMD & stereo matvecs**: `V` ([src/vec.h](src/vec.h)) holds 4 doubles (AVX2 on x86-64, 2× `float64x2_t` on ARM64 NEON) — 4 devices in mono (`sides = 1`), or 2 devices × 2 channels in stereo (`sides = 2`). `A`, `B`, and `K` are read once per row for both stereo channels (`TWICE = true`, `weave`/`weaveAdd`), halving stereo matrix memory and bandwidth.
- **Sparse matrices**: `A`, `B`, `K`, and the cached inverse `S = (I - K*G)^-1` are packed into row strips (`Packed`: `a4`, `b4`, `k4`, `s4`) keeping only active columns; `strideA` avoids 512-byte L1D set aliasing, and dense matrices exceeding 32 KB (`groups * cols > 1024`) stay strip-packed for L1D-contiguous streaming.
- **Cached inverse reuse & fast elimination**: When `n >= 8` active Newton unknowns, `Stage` caches `S` and solves subsequent steps via 1–3 matrix-vector rounds (`reuse<C>`) instead of dense Gaussian elimination (backing off when `uses < 24` so `NP^2 * nv` inversions amortize). `Stage::quick()` validates pivot growth against the row infinity norm `max(1, max_c |J[r, c]|)` so high-gain pentode cascades don't fall back unnecessarily to scalar `careful()`.

---

## 2. What the Engine Already Does Automatically

Do not duplicate these in netlists — they apply automatically to every existing and future pedal or amp:

- **4-wide SIMD packs for all major device types**: `Bipolars` (`Q`), `Jfets` (`J`), `Mosfets` (`M`), `Diodes`/`Twins` (`D`), `Triodes` (`DZTRIODE`), `Korens` (`TRIODE`), `Pentodes` (`PENTODE`), and `Amplifiers` (`Y` OTA).
- **Pooled cubic Hermite LUT (`PowTab`) for `DZTRIODE`**: 256-interval LUT shared across packs with the same exponent (`gamma`/`xi`), portable across AVX2 and NEON.
- **Device & Newton fast paths**:
  - Plain diodes (no `cjo`/`tt`, e.g. op-amp clamps): reverse-biased predictor (`sink = -1e9`), cutoff skip (`v < -45*nf`), and convergence exemption so inactive clamp diodes cost almost zero Newton work.
  - BJTs: reverse-biased `er` exponential skip.
  - `DZTRIODE`: tighter grid-cutoff skip (`cg*v < -18`).
  - Depletion charge: `1/sqrt(x)` fast path when `m = 0.5`.
  - `Pack::active`: spare SIMD lanes masked out so unused lanes never trigger active branches.
- **Load-time netlist reductions**:
  - Parallel `C` parts between the same two nodes merge automatically.
  - Identical parallel `U` tubes (even behind equal series stopper resistors) merge automatically into one scaled tube (`together()`).
- **Automatic exact unidirectional Block-DAG / SCC partitioning**:
  - Splits across strictly unidirectional boundaries: `E`/`G`/`F` controlled sources, `A` delay/spring lines, `N` CMOS logic, `O` optical lamp/LED→photocell links, `V BY=`, cloned ideal DC voltage rails, and cloned ideal `p.in` (when guitar pickup loading is off).
  - Prunes completely unreachable dead islands from audio `step()` while preserving full DC `operating` voltages in `rest()`.
  - Runs autonomous stages (`!reachIn`) and single-output stages (`two && sides == 2`, e.g. left/right power amps) with `sides = 1` in stereo.
  - Single-live-stage circuits take a direct fast path (`single->stepDirect<C>`).
- **Automatic large-cap supply-rail live-sag decoupling**:
  - On heavy circuits (`totNP >= 18`) that don't already split cleanly, identifies a minimal set of grounded `>= 20 µF` power-supply filter rails (strictly excluding signal, grid/gate, cathode/emitter, pot-wiper, and internal `.subckt` nodes) whose cut splits the circuit into `>= 2` heavy nonlinear stages.
  - Keeps filter caps and shunt loads (e.g. `CC`, `RREV`) on the supply-feeding stage, passes live rail voltage downstream, and feeds exact drawn branch current back into the rail node (1-sample = 5.2 µs lag at 192 kHz, preserving live sag).
  - Converges cyclic DC equilibrium via damped fixed-point iteration in `Circuit::rest()` (zero startup transient).
- **Automatic impedance-verified coupling-capacitor partitioning**:
  - On heavy monolithic circuits (`totNP >= 24`, single-output) without an ideal `E`/`G` split, checks coupling capacitors (`C`) separating `>= 4`-port subcircuits where the downstream node has no non-follower nonlinear load and small-signal `|Z_up(jw) / Z_dn(jw)| <= 0.08` across 20 Hz–20 kHz (both active and worst-case clipping).
  - Splits unidirectionally across the coupling capacitor and stamps an exact AC-coupled passive shunt termination (`C_ser` + `G_sh || C_sh`) on the upstream node (zero DC bias shift, unconditionally stable) while keeping exact live current-load feedback on decoupled `>= 20 µF` B+ supply rails (e.g. `SVT`, `5150`, `Rockerverb 50`).

---

## 3. Per-Model Authoring Tips (`pedal.txt` / `.cir`)

When creating or optimizing a pedal/amp netlist:

1. **Use the native `.model <name> SPRING` model for spring reverbs** instead of building a tank from dozens of discrete MNA delay lines (`A`) and passive allpasses.
   - Runs a 100-section nested Thiran ISAF dispersive model (2 springs × stereo packed in one 4-wide `V`) at ~48 kHz sub-rate (~35–45 Mcyc/s standalone).
   - Reference examples: `Orange Rockerverb 50`, `Roland JC-120`, `Fender 6G15`.
2. **Gate bypassed subcircuits with `.only` when they still touch a live node.**
   - Completely disconnected islands are pruned automatically by the engine, but a switch that merely shorts across an RLC graphic EQ or tone network leaves those caps/coils/pots attached to live nodes.
   - Wrap bypassed sections in `.only Switch "In"` (and add any bypass equivalent resistor under `.only Switch "Out"`, e.g. `REQOFF` in `Mesa Mark IIC+`).
3. **Use ideal `V` sources for regulated rails where supply sag is not modeled.**
   - Ideal grounded `V` chains (`V name rail 0 volts`, not sensed by `F` or `BY=`) are automatically cloned across Block-DAG stages with zero coupling.
4. **Keep large B+ filter capacitors (`>= 20 µF`) directly from the supply rail to ground (or an ideal rail).**
   - This lets the automatic supply-rail decoupler recognize the rail and split heavy multi-stage tube amps cleanly while keeping authentic live supply sag.
5. **Model high-Z buffers/isolation stages cleanly with `E`/`G` where physically appropriate.**
   - Unidirectional `E`/`G` boundaries allow zero-delay, zero-error exact splits between preamp, EQ, and power amp stages when paired with supply-rail decoupling.
6. **Keep identical parallel output tubes identical in model and stopper values.**
   - Matching model names and equal stopper resistors lets `together()` automatically collapse push-pull pairs/quads into fewer tubes.
7. **Don't manually split or simplify op-amp chains for speed.**
   - Plain op-amp clamp diodes already skip Jacobian work when reverse-biased and pack 4-wide; keeping them together is faster than splitting them.

---

## 4. Benchmarking & Verification Protocol

- **Measure CPU cycles, not wall time**: Use `QueryThreadCycleTime` (`Mcyc/s` = cycles/sec normalized to real-time audio rate) with **3-pass interleaved A/B medians** (alternate base and new on each pass to cancel thermal/turbo drift).
  - On Windows, do **not** pin to CPU 0 (`affinity 1`), which handles system interrupts and adds noise.
- **Test all modes**:
  - Mono (`sides = 1`) and stereo (`sides = 2`, with distinct left/right inputs to verify stereo independence).
  - `pickup` (guitar loading disables `p.in` cloning), live knob movement (`move` / `turn` + `fold` + `calm`), `twice` (2× oversampling), and hot/max-gain settings (e.g. `Insurgent Flux=1`, `Mesa Mark IIC+` Lead full).
- **Check accuracy across the full catalog**:
  - Waveform `ESR` (`||y_new - y_base||^2 / ||y_base||^2`), worst 1/3-octave band difference (dB, 60 Hz–16 kHz), DC operating-point diff (`rest`), and `stuck` count across every pedal in `pedals/`.
- **SIMD portability**: Keep all SIMD helpers in [src/vec.h](src/vec.h) implemented for both x86-64 AVX2 and ARM64 NEON.

---

## 5. Known Dead Ends (Already Tested — Do Not Revisit)

- **Relaxing op-amp `Rin >= 1e9` to split op-amp chains**: Regressed `TTTSNB Preamp` (-106%), `TTTSNB EQ` (-37%), and `Intersound IVP` (-15%). Plain clamp diodes already skip Newton elimination (`n = 0`) when reverse-biased; splitting breaks 4-wide SIMD packing and multiplies `step()` call overhead.
- **Splitting small/medium low-iteration circuits (`totNP < 18` or `iter ~ 1.00`)**: Splitting `Fender 6G15` (`NP = 11`, 4 triodes -> `7 + 4`) regressed -17% to -21% because all 4 triodes already packed into one full AVX2 `Triodes` vector. Splitting `Uni-Vibe` (`iter ~ 1.001`) regressed -6% in stereo / -11% in mono because `s4` was already block-diagonal sparse and splitting fragmented `Bipolars` packs.
- **Heap-allocating `KU`/`J`/`S` via `std::vector` inside `Stage`**: Regressed unpartitioned heavy amps by -2% to -3.6% from pointer indirection inside inner loops. Keep `alignas(32)` inline arrays on heap-allocated `Stage` objects.
- **Folding triode-strapped pentodes or shorted-gate MOSFETs into scalar `Others`**: Regressed -13% to -19% by breaking 4-wide SIMD packs.
- **Relaxing `a4` sparsity threshold to `1e-7`**: Broke `Mesa Mark IIC+` stereo (`ESR = 0.30`).
- **Sparsifying `s4` to `1e-3` or replacing `S` with Woodbury LU**: Regressed `Uni-Vibe` by -45% to -89%.
- **Raising MOSFET predictor `bold` to `1.5`**: Regressed `Insurgent Flux=1` by -27%.
- **Naive passive-node signal splits**: Splitting across a passive signal node whose downstream stage draws nonlinear current (e.g. `Soldano SLO-100` master volume `mv` into a clipping phase-inverter grid) caused `ESR = 7.2e-2` at full gain. Only split strictly unidirectional signal edges or large-cap (`>= 20 µF`) supply rails.
- **Unbounded FIR ripple filters inside `Spring`**: Peak gain `(1+r)^2 > 1` can self-oscillate in the feedback loop; keep pre-echo/ripple diffusion strictly unit-magnitude (Schroeder allpasses).
