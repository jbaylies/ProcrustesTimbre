/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include "dsp/Descriptor.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace procrustes
{

/** One captured pair: the source descriptor and the target it should map to. */
struct Anchor
{
    Vec source {};
    Vec target {};
    float sourceDb = -120.0f;
    float targetDb = -120.0f;
};

struct SolveOptions
{
    int sourceDims = maxDims;     // D, the source descriptor dimensions used
    int targetDims = maxDims;     // D_B
    int rank = maxDims;           // k_user: the PCA rank asked for
    bool properRotation = true;   // SO(k) instead of O(k)
    bool standardize = true;      // z-score every dimension by the anchors' spread
    bool targetIsNormalized = false; // Mode B: targets are 0..1 control values
};

/** Everything the audio thread needs to map a frame, as a fixed-size value
    that the triple buffer can copy. All in single precision.

        u      = (z_A - muA) * invSigmaA          (standardised source)
        v      = T u                              (standardised target)
        z_B    = muB + sigmaB * v
        output = (z_B - lo) / (hi - lo)           (0..1 before clipping)
        xy     = P v                              (manifold view) */
struct TransformModel
{
    bool valid = false;
    std::uint32_t generation = 0;
    int sourceDims = 0, targetDims = 0;
    Vec muA {}, invSigmaA {}, muB {}, sigmaB {};
    std::array<Vec, maxDims> T {}; // row-major, targetDims x sourceDims used
    Vec lo {}, hi {};
    std::array<Vec, 2> P {};
    std::array<float, 2> viewCentre {}, viewHalfSize { 1.0f, 1.0f };

    /** Maps a source descriptor into target space (z_B) and the view (xy). */
    void map (const Vec& source, Vec& target, std::array<float, 2>& xy) const noexcept;

    /** Where a target-space vector lands in the view. */
    std::array<float, 2> project (const Vec& target) const noexcept;
};

/** The result of a solve, with what the UI shows about it. */
struct SolveResult
{
    TransformModel model;
    bool ok = false;
    std::string message;       // why it failed, or a short summary
    int numAnchors = 0;
    int rank = 0;              // k actually used
    double scale = 0.0;        // s
    double residual = 0.0;     // ||Z_Bk - s R Z_Ak||_F / ||Z_Bk||_F
    double quality = 0.0;      // tr(Sigma') / (||Z_Ak|| ||Z_Bk||), 0..1
    double determinant = 0.0;  // det R
    double solveMicros = 0.0;
    std::vector<std::array<float, 2>> targetPoints;  // each anchor's target in the view
    std::vector<std::array<float, 2>> alignedPoints; // each anchor's mapped source in the view

    /** k x k rotation, kept for the tests. Column-major. */
    std::vector<double> rotation;
};

/** Closed-form orthogonal Procrustes with automatic PCA rank guard,
    standardisation, SO(k) correction and variance-matching scale.
    Allocates; runs on the solver thread (or a test), never the audio thread. */
SolveResult solveProcrustes (const std::vector<Anchor>& anchors, const SolveOptions& options);

} // namespace procrustes
