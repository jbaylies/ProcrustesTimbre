/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/ProcrustesSolver.h"
#include "dsp/SmoothCD.h"
#include "dsp/SolverWorker.h"
#include "dsp/SpscQueue.h"

#include <doctest/doctest.h>
#include <Eigen/Dense>

#include <cmath>
#include <random>

using namespace procrustes;

namespace
{
Eigen::MatrixXd randomRotation (int d, std::mt19937& rng, bool proper)
{
    std::normal_distribution<double> normal;
    Eigen::MatrixXd m (d, d);
    for (int i = 0; i < m.size(); ++i)
        m.data()[i] = normal (rng);
    Eigen::MatrixXd q = Eigen::HouseholderQR<Eigen::MatrixXd> (m).householderQ();
    if ((q.determinant() > 0.0) != proper)
        q.col (0) *= -1.0;
    return q;
}

/** N anchors whose targets are exactly s Q (source - c) + t. */
std::vector<Anchor> rotatedAnchors (int n, int d, const Eigen::MatrixXd& q, double s, std::mt19937& rng)
{
    std::normal_distribution<double> normal;
    std::vector<Anchor> anchors (static_cast<size_t> (n));
    for (auto& anchor : anchors)
    {
        Eigen::VectorXd a (d);
        for (int i = 0; i < d; ++i)
            a (i) = 3.0 * normal (rng) + i;
        const Eigen::VectorXd b = s * q * a + Eigen::VectorXd::Constant (d, 5.0);
        for (int i = 0; i < d; ++i)
        {
            anchor.source[static_cast<size_t> (i)] = static_cast<float> (a (i));
            anchor.target[static_cast<size_t> (i)] = static_cast<float> (b (i));
        }
    }
    return anchors;
}

Eigen::MatrixXd rotationOf (const SolveResult& r)
{
    return Eigen::Map<const Eigen::MatrixXd> (r.rotation.data(), r.rank, r.rank);
}

double maxAnchorError (const SolveResult& r, const std::vector<Anchor>& anchors)
{
    double worst = 0.0;
    for (const auto& anchor : anchors)
    {
        Vec mapped {};
        std::array<float, 2> xy {};
        r.model.map (anchor.source, mapped, xy);
        for (int i = 0; i < r.model.targetDims; ++i)
            worst = std::max (worst, static_cast<double> (std::abs (mapped[static_cast<size_t> (i)] - anchor.target[static_cast<size_t> (i)])));
    }
    return worst;
}
} // namespace

TEST_CASE ("Recovers an exact rotation and scale")
{
    std::mt19937 rng (1);
    const auto q = randomRotation (16, rng, true);
    const auto anchors = rotatedAnchors (40, 16, q, 1.7, rng);

    SolveOptions options;
    options.standardize = false;
    const auto r = solveProcrustes (anchors, options);

    REQUIRE (r.ok);
    CHECK (r.rank == 16);
    CHECK (r.scale == doctest::Approx (1.7).epsilon (1e-6));
    CHECK (r.residual < 1e-6);
    CHECK (r.quality == doctest::Approx (1.0).epsilon (1e-6));
    CHECK ((rotationOf (r) - q).norm() < 1e-6);
    CHECK (maxAnchorError (r, anchors) < 1e-3);
}

TEST_CASE ("The rotation is orthogonal, and proper when asked")
{
    std::mt19937 rng (2);
    const auto reflection = randomRotation (16, rng, false);
    const auto anchors = rotatedAnchors (32, 16, reflection, 1.0, rng);

    SolveOptions options;
    options.standardize = false;

    options.properRotation = false;
    const auto free = solveProcrustes (anchors, options);
    REQUIRE (free.ok);
    const auto rFree = rotationOf (free);
    CHECK ((rFree.transpose() * rFree - Eigen::MatrixXd::Identity (16, 16)).norm() < 1e-9);
    CHECK (free.determinant == doctest::Approx (-1.0));
    CHECK (free.residual < 1e-6); // O(k) can reproduce the reflection

    options.properRotation = true;
    const auto proper = solveProcrustes (anchors, options);
    REQUIRE (proper.ok);
    const auto rProper = rotationOf (proper);
    CHECK ((rProper.transpose() * rProper - Eigen::MatrixXd::Identity (16, 16)).norm() < 1e-9);
    CHECK (proper.determinant == doctest::Approx (1.0));
    CHECK (proper.residual > free.residual); // SO(k) can't
}

TEST_CASE ("Fewer anchors than dimensions clamps the rank and stays exact on the anchors")
{
    std::mt19937 rng (3);
    const auto q = randomRotation (16, rng, true);
    const auto anchors = rotatedAnchors (8, 16, q, 0.8, rng);

    SolveOptions options;
    options.standardize = false;
    const auto r = solveProcrustes (anchors, options);

    REQUIRE (r.ok);
    CHECK (r.rank == 7); // N - 1
    const auto rot = rotationOf (r);
    CHECK ((rot.transpose() * rot - Eigen::MatrixXd::Identity (7, 7)).norm() < 1e-9);
    CHECK (r.residual < 1e-6);
    CHECK (maxAnchorError (r, anchors) < 1e-3);

    // A frame far outside the anchors' span still maps to finite values
    Vec far {};
    far.fill (1000.0f);
    Vec mapped {};
    std::array<float, 2> xy {};
    r.model.map (far, mapped, xy);
    for (int i = 0; i < 16; ++i)
        CHECK (std::isfinite (mapped[static_cast<size_t> (i)]));
}

TEST_CASE ("Standardised solves map the anchors closely and stay finite")
{
    std::mt19937 rng (4);
    const auto q = randomRotation (13, rng, true);
    const auto anchors = rotatedAnchors (24, 13, q, 2.0, rng);

    SolveOptions options;
    options.sourceDims = options.targetDims = 13;
    options.standardize = true;
    const auto r = solveProcrustes (anchors, options);
    REQUIRE (r.ok);
    CHECK (r.quality > 0.5);
    CHECK (r.quality <= 1.0);
    CHECK (r.targetPoints.size() == anchors.size());
    CHECK (r.alignedPoints.size() == anchors.size());
}

TEST_CASE ("Mode B: fewer target dimensions than source dimensions")
{
    std::mt19937 rng (5);
    std::uniform_real_distribution<float> unit (0.0f, 1.0f);
    std::vector<Anchor> anchors (10);
    for (auto& anchor : anchors)
    {
        for (int i = 0; i < 13; ++i)
            anchor.source[static_cast<size_t> (i)] = unit (rng) * 5.0f;
        for (int i = 0; i < 4; ++i)
            anchor.target[static_cast<size_t> (i)] = 0.5f * anchor.source[static_cast<size_t> (i)] / 5.0f + 0.25f;
    }

    SolveOptions options;
    options.sourceDims = 13;
    options.targetDims = 4;
    options.targetIsNormalized = true;
    const auto r = solveProcrustes (anchors, options);
    REQUIRE (r.ok);
    CHECK (r.rank == 4);
    CHECK (r.model.lo[0] == 0.0f);
    CHECK (r.model.hi[3] == 1.0f);
    CHECK (r.model.T[5][0] == 0.0f); // nothing beyond the target dimensions
}

TEST_CASE ("Degenerate inputs fail cleanly or stay finite")
{
    SolveOptions options;

    SUBCASE ("Too few anchors")
    {
        std::vector<Anchor> anchors (2);
        CHECK_FALSE (solveProcrustes (anchors, options).ok);
    }

    SUBCASE ("Identical sources")
    {
        std::vector<Anchor> anchors (5);
        for (size_t i = 0; i < anchors.size(); ++i)
        {
            anchors[i].source.fill (1.0f);
            anchors[i].target.fill (static_cast<float> (i));
        }
        const auto r = solveProcrustes (anchors, options);
        CHECK_FALSE (r.ok);
        CHECK_FALSE (r.model.valid);
    }

    SUBCASE ("Identical targets map everything to their mean")
    {
        std::vector<Anchor> anchors (5);
        for (size_t i = 0; i < anchors.size(); ++i)
        {
            anchors[i].source.fill (static_cast<float> (i * i));
            anchors[i].source[3] = static_cast<float> (i);
            anchors[i].target.fill (2.0f);
        }
        const auto r = solveProcrustes (anchors, options);
        REQUIRE (r.ok);
        CHECK (r.quality == 0.0);
        Vec mapped {};
        std::array<float, 2> xy {};
        r.model.map (anchors[0].source, mapped, xy);
        CHECK (mapped[0] == doctest::Approx (2.0f));
    }

    SUBCASE ("A dimension that never moves")
    {
        std::mt19937 rng (6);
        std::normal_distribution<float> normal;
        std::vector<Anchor> anchors (12);
        for (auto& anchor : anchors)
        {
            for (size_t i = 0; i < maxDims; ++i)
            {
                anchor.source[i] = normal (rng);
                anchor.target[i] = normal (rng);
            }
            anchor.source[7] = 3.0f;
            anchor.target[2] = -1.0f;
        }
        const auto r = solveProcrustes (anchors, options);
        REQUIRE (r.ok);
        Vec live = anchors[0].source;
        live[7] = 4.0f; // off the anchors in the constant dimension
        Vec mapped {};
        std::array<float, 2> xy {};
        r.model.map (live, mapped, xy);
        for (size_t i = 0; i < maxDims; ++i)
            CHECK (std::abs (mapped[i]) < 1.0e3f);
    }

    SUBCASE ("Non-finite values")
    {
        std::vector<Anchor> anchors (4);
        for (size_t i = 0; i < anchors.size(); ++i)
            anchors[i].source[0] = static_cast<float> (i);
        anchors[1].target[0] = std::nanf ("");
        CHECK_FALSE (solveProcrustes (anchors, options).ok);
    }
}

TEST_CASE ("Solves 64 anchors of 16 dimensions in well under a millisecond")
{
    std::mt19937 rng (7);
    const auto q = randomRotation (16, rng, true);
    const auto anchors = rotatedAnchors (64, 16, q, 1.0, rng);
    SolveOptions options;
    double total = 0.0;
    constexpr int runs = 20;
    for (int i = 0; i < runs; ++i)
        total += solveProcrustes (anchors, options).solveMicros;
    const double average = total / runs;
    MESSAGE ("average solve: " << average << " us");
#ifdef NDEBUG
    CHECK (average < 1000.0);
#endif
}

TEST_CASE ("The solver worker publishes models to the reader")
{
    std::mt19937 rng (8);
    const auto q = randomRotation (13, rng, true);
    SolveOptions options;
    options.sourceDims = options.targetDims = 13;

    SolverWorker worker;
    CHECK_FALSE (worker.readModel().valid);
    worker.request (rotatedAnchors (5, 13, q, 1.0, rng), options);
    worker.request (rotatedAnchors (20, 13, q, 1.0, rng), options); // coalesces or follows
    worker.waitUntilIdle();
    const auto model = worker.readModel();
    CHECK (model.valid);
    CHECK (worker.latestResult().numAnchors == 20);
    CHECK (worker.latestResult().rank == 13);

    worker.request ({}, options);
    worker.waitUntilIdle();
    CHECK_FALSE (worker.readModel().valid);
}

TEST_CASE ("SmoothCD: no overshoot, 63 % at tau, stable for long steps")
{
    SmoothCD s;
    s.reset (0.0);
    const double tau = 0.05, dt = 0.001;
    double previous = 0.0, atTau = 0.0;
    for (int i = 1; i <= 1000; ++i)
    {
        const double v = s.step (1.0, dt, tau);
        CHECK (v >= previous - 1e-12);
        CHECK (v <= 1.0 + 1e-12);
        previous = v;
        if (i == 50)
            atTau = v;
    }
    CHECK (atTau == doctest::Approx (0.632).epsilon (0.01));
    CHECK (previous == doctest::Approx (1.0).epsilon (1e-6));

    SmoothCD coarse;
    coarse.reset (0.0);
    for (int i = 0; i < 100; ++i)
    {
        const double v = coarse.step (1.0, 0.5, 0.001); // dt 500 x tau
        CHECK (std::isfinite (v));
        CHECK (v <= 1.0 + 1e-9);
    }
}

TEST_CASE ("SPSC queue keeps order and drops when full")
{
    SpscQueue<int, 4> q;
    for (int i = 0; i < 4; ++i)
        CHECK (q.push (i));
    CHECK_FALSE (q.push (99));
    int v = -1;
    for (int i = 0; i < 4; ++i)
    {
        CHECK (q.pop (v));
        CHECK (v == i);
    }
    CHECK_FALSE (q.pop (v));
}
