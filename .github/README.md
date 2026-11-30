# ProcrustesTimbre

Play one instrument, hear another one follow. ProcrustesTimbre listens to a
live **source** instrument and maps its timbre onto the timbre space of a
**target** synth or instrument, then sends the result out as MIDI CC, OSC and
automatable parameters.

There is no neural network to train. You capture a handful of paired
"anchors" (this sound on my instrument should be that sound on the target),
and the plugin solves the best rotation and scale between the two timbre
spaces in closed form (orthogonal Procrustes, via a small SVD) in well under
a millisecond. The idea comes from the Platonic Representation Hypothesis:
different "views" of the same thing tend to share geometry, so a rotation is
often enough to line them up.

Built with [YUP](https://github.com/kunitoki/yup) and
[Eigen](https://eigen.tuxfamily.org) as VST3, AU, CLAP and a standalone app,
for macOS, Windows and Linux (x86_64).

![ProcrustesTimbre: alignment readouts and analysis controls on top, the shared manifold in the middle with the anchor bank to its right, output meters and MIDI/OSC routing along the bottom](screenshot.png)

## How to use it

1. Put ProcrustesTimbre on your instrument's track. Its audio passes through
   untouched (zero latency); the plugin only listens.
2. **Mode A (Sidechain):** route the target synth, or a recording of it, to the
   sidechain input. **Mode B (Params):** pick how many control values the
   target needs (*Target Dims*) and set them by dragging the white marks on the
   meters, by automating the *Target 1..16* parameters, or by sending the
   target's CCs into the plugin.
3. Play a sound on the source (and the matching sound on the target) and press
   **Capture Pair**. It averages 150 ms of descriptors above the gate. Do this
   for 3 to 64 contrasting pairs: dark/bright, soft/hard, breathy/clean.
   Each capture re-solves immediately.
4. Play. The glowing cursor shows where your instrument lands on the target's
   timbre map, and the 16 outputs follow it.
5. Send the outputs somewhere: the **MIDI out** (CC 20-35 on channel 1 by
   default) to the target synth's MIDI learn, the **Mapped Out 1..16**
   parameters to anything your DAW can link them to, or **OSC** to
   `127.0.0.1:9000`.

You can also capture in two steps: **1 Source** latches the source, then
**2 Target** completes the pair, for when you can't play both at once. A MIDI
note-on into the plugin, or the *Capture Pair* parameter going on, captures a
pair too. Each anchor in the list has a recapture and a delete button.

## Controls

| Control | What it does |
|---|---|
| **Gate** | Frames below this level are ignored: they never go into a capture, and while the source is below it the outputs hold still. |
| **Smoothing** | Time constant (1-250 ms) of the critically damped smoother on every output. No overshoot, no zipper steps. |
| **PCA Rank** | The rank *k* of the subspace the rotation works in, 2-16. It's clamped automatically to N - 1 anchors (and to the dimensions), so a few anchors can't produce an unconstrained rotation. |
| **FFT / Hop** | Analysis window (512, 1024, 2048) and hop (128, 256, 512). Smaller hops update faster. |
| **Rotation** | *SO(k)* allows only proper rotations; *O(k)* also allows reflections. |
| **Standardize** | Scales each descriptor dimension by its spread across the anchors, so the low MFCCs don't dominate the fit. |
| **Target** | *Sidechain* (Mode A) or *Params* (Mode B). Each mode keeps its own anchor bank. |
| **Descriptors** | 13 MFCCs (c1-c13), or 16 with the spectral centroid, spread and flatness. MFCCs leave out c0, so they ignore loudness. |
| **Target Dims** | Mode B: how many control values each anchor pairs with (1-16). |
| **MIDI CC out / Channel / First CC** | Output *i* goes to CC *First CC + i*, sent only when its 7-bit value changes. |
| **Output** | *Clip* maps the anchors' range (plus 10 %) to 0..1 and clips. *Soft* squashes it through a tanh instead. |
| **OSC out / host:port** | Sends `/procrustes/mapped f...` and `/procrustes/pca x y` at 60 Hz. |
| **Save / Load JSON** | The whole setup: anchors, settings, OSC target and the solved transform. It's also saved with your project. |

The header shows the **alignment quality** (how much of the anchors'
structure the rotation explains: the normalised Procrustes correlation
tr(Σ) / (‖A‖‖B‖)), the rank used, the scale, the transfer residual
‖B − sRA‖ / ‖B‖ and the solve time.

## The math

With the N anchors as columns of *A* (source descriptors) and *B* (targets):

1. Centre both on their means, and optionally divide each dimension by its
   standard deviation (floored at 5 % of the typical spread).
2. Choose *k* = min(rank, D, D_B, N − 1) and project both onto their top *k*
   principal axes *W_A*, *W_B* (skipped when *k* covers both spaces).
3. Take the SVD of the cross-covariance *M = B_k A_kᵀ = UΣVᵀ*; the rotation is
   *R = UVᵀ*, with the last axis flipped when *det(UVᵀ) < 0* and SO(k) is on.
4. The scale *s = ‖B_k‖ / ‖A_k‖* matches the target's spread, so the outputs
   keep the target's full range even when the fit is loose.
5. Live: *ẑ_B = μ_B + s W_B R W_Aᵀ (z_A − μ_A)*, then smoothed.

The solve runs on a worker thread; the result reaches the audio thread
through a wait-free triple buffer. The audio thread never allocates, locks or
makes system calls; OSC and parameter updates happen on the message thread.

## Building

Needs CMake 3.31 and a C++20 compiler. YUP is a submodule; YUP fetches Eigen
and the plugin SDKs on the first configure.

```bash
git clone --recursive https://github.com/jbaylies/ProcrustesTimbre
cd ProcrustesTimbre
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/procrustes_tests
```

On Windows use `-G "Visual Studio 17 2022" -A x64`. Debug and Release builds
copy the plugins into your user plugin folders; pass
`-DPROCRUSTES_INSTALL_PLUGINS=OFF` to skip that. `scripts/` builds the release
packages.

## License

MIT, see [LICENSE](../LICENSE). The libraries it's built with are listed in
each release's `THIRD_PARTY_LICENSES.txt`.
