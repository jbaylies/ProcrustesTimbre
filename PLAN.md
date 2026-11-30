# Project: ProcrustesTimbre (Cross-Platform YUP Audio Plugin for Real-Time Orthogonal Procrustes Timbre Mapping)

## 1. Objective & Core Concept
Build a lightweight, cross-platform VST3/CLAP/AU/Standalone audio plugin in C++20 using the **YUP framework** (`https://github.com/kunitoki/yup`, modeled on `https://github.com/kunitoki/yup-template`) and **Eigen** (header-only `JacobiSVD`, uniform across macOS and Windows without platform-specific LAPACK wrappers).

The plugin implements **closed-form Orthogonal Procrustes Alignment** (inspired by Hazy Research's *Plato's Key* / Platonic Representation Hypothesis) to map the real-time timbral descriptor manifold of a live **Source instrument** (on the main stereo bus) onto the timbral/control manifold of a **Target synth or instrument** (on the stereo sidechain bus, or via internal preset parameter anchors).

Instead of iterative neural network training, the user captures $N$ paired "anchor" snapshots (e.g., 16–64 pairs of `[Source Timbre Vector, Target Timbre/Parameter Vector]`), and the plugin solves the exact closed-form orthogonal rotation $R$ and global scalar $s$ via thin Singular Value Decomposition (SVD) in <1 ms on a background thread, then applies the transformation lock-free in the audio callback to output continuous control signals (plugin parameters, MIDI CC/MPE, and OSC).

> **Implementation Note:** Before writing plugin boilerplate, inspect `examples/plugin` and `AGENTS.md` inside the fetched `kunitoki/yup` checkout to verify exact current `yup::AudioProcessor`, `yup::AudioProcessorEditor`, bus layout, MIDI output, and `yui` / `yup::Component` signatures, as well as whether `yup` includes an FFT utility (otherwise bundle a small single-file FFT such as `kissfft` or `pffft`).

---

## 2. Mathematical Specification
Let $A \in \mathbb{R}^{D \times N}$ be the matrix of $N$ captured Source descriptor vectors ($z_A^{(i)} \in \mathbb{R}^D$) and $B \in \mathbb{R}^{D \times N}$ be the corresponding paired Target vectors ($z_B^{(i)} \in \mathbb{R}^{D_B}$), where $D = 13$ (MFCCs 1–13, optionally extendable to 16 with normalized Spectral Centroid, Spread, and Flatness).

1. **Centering & Standardization:**
   Compute the anchor means:
   $$\mu_A = \frac{1}{N} \sum_{i=1}^N z_A^{(i)}, \qquad \mu_B = \frac{1}{N} \sum_{i=1}^N z_B^{(i)}$$
   Form centered matrices $\tilde{Z}_A = A - \mu_A \mathbf{1}^\top$ and $\tilde{Z}_B = B - \mu_B \mathbf{1}^\top$.
   Because MFCCs have widely different variances across coefficients (e.g., MFCC 1 vs. MFCC 13), optionally standardize (z-score) each feature dimension using anchor standard deviations $\sigma_A, \sigma_B$ (with an $\epsilon$ floor) prior to alignment so low-order coefficients do not dominate the Euclidean fit, then un-standardize on reconstruction.

2. **Subspace Rank & Closed-Form Orthogonal Procrustes:**
   * **Automatic Rank Guard ($N \le D$):** When $N \le D$, the cross-covariance matrix is rank-deficient ($\operatorname{rank} \le N - 1$), leaving an unconstrained null space where arbitrary rotations can distort live frames outside the anchor span. Automatically clamp the working PCA subspace rank to:
     $$k = \min(k_{\text{user}}, D, D_B, N - 1)$$
     Project $\tilde{Z}_A$ and $\tilde{Z}_B$ onto their top $k$ principal components ($W_A \in \mathbb{R}^{D \times k}$, $W_B \in \mathbb{R}^{D_B \times k}$) when $k < \max(D, D_B)$. This also handles **Mode B** cleanly when $D_B < D$ without zero-padding Target vectors (which would leak energy into unused dimensions).
   * **Rotation $R$:** Compute the cross-covariance matrix $M = \tilde{Z}_{B,k} \tilde{Z}_{A,k}^\top \in \mathbb{R}^{k \times k}$ and take its thin SVD:
     $$M = U \Sigma V^\top$$
     * Unconstrained orthogonal $O(k)$: $R = U V^\top$.
     * Proper rotation $SO(k)$ (user toggle, prevents reflections): flip the sign of the last singular vector when $\det(UV^\top) < 0$:
       $$R = U \operatorname{diag}(1, \dots, 1, \det(UV^\top)) V^\top$$
   * **Global Scale $s$:** Use variance-matching Frobenius scale:
     $$s = \frac{\|\tilde{Z}_{B,k}\|_F}{\|\tilde{Z}_{A,k}\|_F + \epsilon}$$
     *(Note: this intentionally preserves the Target manifold's dynamic range even when alignment residuals are high, unlike least-squares optimal scaling $\operatorname{tr}(\Sigma)/\|\tilde{Z}_{A,k}\|_F^2$ which shrinks toward $\mu_B$ when correlation is weak.)*

3. **Real-Time Inference (Audio Thread):**
   For every incoming descriptor frame $z_A(t)$:
   $$\hat{z}_B(t) = \mu_B + s W_B R W_A^\top (z_A(t) - \mu_A)$$
   Smooth each output dimension with a **critically damped spring-mass-damper (`SmoothCD`)** (parameterized by smooth time $\tau \in [1\text{ ms}, 250\text{ ms}]$) so live timbral glides produce click-free, natural parameter trajectories without zipper noise.

---

## 3. Architecture & Threading Model

### Directory Structure
```text
ProcrustesTimbre/
├── CMakeLists.txt              # FetchContent for kunitoki/yup + Eigen3 + test framework (doctest/Catch2)
├── Source/
│   ├── PluginProcessor.h/.cpp  # Audio/MIDI I/O, triple-buffered state swap, parameter layout
│   ├── PluginEditor.h/.cpp     # YUP reactive UI: 2D PCA manifold visualizer + Anchor Table + Controls
│   ├── dsp/
│   │   ├── FeatureExtractor.h/.cpp  # Lock-free STFT -> Mel Filterbank -> DCT (13 MFCCs + spectral descriptors)
│   │   ├── ProcrustesSolver.h/.cpp  # Eigen JacobiSVD solver, PCA truncation, Frobenius scaling (background thread)
│   │   └── SmoothCD.h               # Critically damped smoothing filter for output control trajectories
│   └── io/
│       └── OscSender.h/.cpp         # Optional UDP OSC packet transmitter (runs off audio thread)
└── Tests/
    └── ProcrustesMathTests.cpp      # Unit tests: R^T R = I, det(R)=+1, synthetic recovery, N<D rank guard, degenerate inputs
```

### Real-Time Safety Rules (Strict)

* **Zero heap allocations, locks, or syscalls on the audio thread.**
* **Wait-Free Triple-Buffered Model Swap:** Because $D \le 16$, `TransformModel` is a fixed-size POD struct (`std::array` / fixed-size `Eigen::Matrix<float, 16, 16>`, ~2 KB). Pre-allocate 3 `TransformModel` slots in a lock-free **triple buffer** using `std::atomic<uint32_t>` so the background solver writes to the back slot and publishes it without locks, reference counting, or audio-thread deallocation (avoiding `std::atomic<std::shared_ptr<T>>`, which is neither lock-free on libc++ nor free of audio-thread `delete`).
* **SPSC Telemetry Queue:** Use a single-producer single-consumer (SPSC) lock-free ring buffer to push descriptor frames and smoothed output vectors from the audio thread to the UI/message thread for 2D PCA trajectory rendering, host parameter updates, and UDP OSC transmission.

---

## 4. Bus Layout, Feature Extraction & Workflow Modes

1. **Bus Layout & Passthrough:**
   * **Main Bus:** Stereo input + Stereo output. Main input audio passes through cleanly to the main output.
   * **Sidechain Bus:** Auxiliary Stereo input bus (Target audio). Sidechain audio is analyzed by `FeatureExtractor` and **does not pass through** to the main output.

2. **Dual-Bus Audio Analysis (`FeatureExtractor`):**
   * Process **Main Bus (Source, mono-summed or L/R)** and **Sidechain Bus (Target, mono-summed or L/R)** in parallel.
   * Configurable FFT size (`512`, `1024`, `2048`) and hop size (`128`, `256`, `512`), Hann window, 26-band Mel filterbank (40 Hz – 16 kHz), log-energy, Type-II DCT -> 13 MFCCs (plus optional normalized spectral centroid, spread, and flatness = $D=16$).
   * Include an **RMS Gate threshold** (dB) so silence/room noise never corrupts anchor captures or pulls live trajectories to zero when the player pauses.

3. **Calibration & Anchor Capture Workflow:**
   * **Capture Mode A (Live Sidechain Pair):** User plays/triggers a sound on Main (Source) and Sidechain (Target) simultaneously (or sequentially via a "Capture Source" -> "Capture Target" two-step latch) and clicks **Capture Anchor** (or triggers via MIDI note / plugin parameter). Averages the descriptor vector over a short window (e.g., 150 ms) to store pair $i$.
   * **Capture Mode B (Target Parameter Vector):** User routes Main audio only, dials in a target synth patch/CC state ($D_B \le 16$), and captures `[Source MFCCs <-> Target Normalized CC Vector]` using subspace projection rather than zero-padding.
   * Whenever an anchor is added, edited, or deleted ($N \ge 3$), immediately dispatch `ProcrustesSolver::solveAsync()` on a worker thread and triple-buffer swap the new transform model.
   * Display **Transfer Residual Error** ($\|\tilde{Z}_{B,k} - s R \tilde{Z}_{A,k}\|_F / \|\tilde{Z}_{B,k}\|_F$) and **Alignment Quality %** in the UI.

4. **Outputs:**
   * **MIDI CC Output (Primary DAW Routing):** Optional mapping of mapped dimensions `1..16` to configurable MIDI CCs (default CC 20–35) on Channel 1, generated sample-accurately in `processBlock`.
   * **OSC Output:** Optional UDP stream (`/procrustes/mapped [f0..f15]`, `/procrustes/pca [x, y]`) to `127.0.0.1:9000` (configurable host/port), sent from a **background/timer thread** reading the SPSC queue (never `sendto()` on the audio thread).
   * **16 Automatable Output Parameters (`Mapped Out 1..16`):** Normalized `0.0..1.0` via configurable min/max calibration bounds or tanh/sigmoid soft-clipping. Updated from the **message/UI timer thread** via `setValueNotifyingHost` (never from `processBlock`), for hosts that support parameter-to-parameter linking.
   * **JSON Preset Serialization:** Save and load all captured anchor pairs, computed matrices, PCA rank $k$, smoothing $\tau$, and I/O mappings inside the plugin's state chunk (`getStateInformation` / `setStateInformation`).

---

## 5. YUP User Interface Design

Build a clean, hardware-inspired dark UI in YUP (`yup::Component`, `yup::Graphics`):

* **Top Bar:** Plugin title, Alignment Quality readout (%), Solve Time ($\mu$s), Gate Threshold slider, Smoothing $\tau$ slider, PCA Rank $k$ slider (`2..16`), Proper Rotation ($SO(k)$ vs $O(k)$) toggle, Feature Standardization toggle, and Save/Load JSON buttons.
* **Center Canvas — Shared Manifold Visualizer:**
  * Interactive 2D scatter plot projecting all captured Source anchors ($s W_B R W_A^\top(z_A^{(i)} - \mu_A) + \mu_B$) and Target anchors ($z_B^{(i)}$) onto the top 2 principal components of $\tilde{Z}_B$, drawing residual error vectors between each aligned pair.
  * Real-time glowing cursor showing the live incoming Source vector $\hat{z}_B(t)$ moving smoothly across the Target manifold.
* **Right Panel — Anchor Bank:** Scrollable list of captured anchors (`#1`..`#N`) with RMS level indicators, individual re-capture button, delete button, "Capture Pair" trigger button, and "Clear All".
* **Bottom Strip — Output Meters & Routing:** 16 vertical bar meters showing live smoothed output values (`0.0–1.0`), MIDI CC enable toggle, and OSC target IP:Port fields.

---

## 6. Execution Plan (Follow Step-by-Step)

1. **Scaffold & Build Verification:** Initialize CMake project fetching `kunitoki/yup` (`main`), `Eigen3` (`3.4+`), and `doctest` (or `Catch2`). Inspect `yup`'s `examples/plugin` and `AGENTS.md` to confirm `yup_audio_plugin` APIs, stereo main + stereo sidechain bus configuration, MIDI output, and FFT availability (bundling `kissfft`/`pffft` if needed). Verify clean compilation of Standalone + VST3/CLAP targets.
2. **Core Math & Unit Tests (`ProcrustesSolver` + `Tests/`):** Implement Eigen thin-SVD Procrustes alignment, automatic $N \le D$ PCA truncation, $SO(k)$ determinant correction, standardization, variance-matching Frobenius scaling, and `SmoothCD`. Write and run `ProcrustesMathTests` verifying orthogonality ($R^\top R = I$), $\det(R) = +1$ under reflection, exact recovery on synthetic rotated/scaled manifolds, $N < D$ rank-deficient stability, zero-variance degenerate inputs, and sub-millisecond solve times.
3. **Real-Time DSP (`FeatureExtractor`):** Implement lock-free STFT + Mel filterbank + DCT MFCC extraction for Main and Sidechain buses with RMS gating and SPSC ring buffer telemetry.
4. **Processor Integration (`PluginProcessor`):** Wire stereo main passthrough + non-passthrough stereo sidechain analysis, async background solver worker, wait-free triple-buffered model swap, MIDI CC generation, off-audio-thread UDP OSC sender and host parameter updates, and JSON state persistence.
5. **YUP GUI (`PluginEditor`):** Build the 2D PCA manifold scatter/trajectory canvas, Anchor Bank manager, and output meter strip. Verify 60 FPS UI rendering with zero audio dropouts.
