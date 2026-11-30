/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#include "dsp/ProcrustesSolver.h"

#include <Eigen/Dense>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace procrustes
{

using Matrix = Eigen::MatrixXd;
using Vector = Eigen::VectorXd;

namespace
{
constexpr double epsilon = 1.0e-9;

/** Per-row standard deviation of an already centred matrix, floored so a
    dimension that barely moves across the anchors can't blow up live
    frames: the floor is 5 % of the typical spread (and never below 1e-6). */
Vector rowSigma (const Matrix& centred)
{
    const auto n = static_cast<double> (centred.cols());
    Vector sigma = (centred.rowwise().squaredNorm() / n).cwiseSqrt();
    const double typical = std::sqrt (sigma.squaredNorm() / static_cast<double> (std::max<Eigen::Index> (1, sigma.size())));
    const double floor = std::max (1.0e-6, 0.05 * typical);
    return sigma.cwiseMax (floor);
}

/** The top k left singular vectors (principal axes) of a centred matrix. */
Matrix principalAxes (const Matrix& centred, int k)
{
    const Eigen::JacobiSVD<Matrix, Eigen::ComputeThinU> svd (centred);
    Matrix axes = Matrix::Zero (centred.rows(), k);
    const auto available = std::min<Eigen::Index> (k, svd.matrixU().cols());
    axes.leftCols (available) = svd.matrixU().leftCols (available);
    return axes;
}
} // namespace

//==============================================================================
void TransformModel::map (const Vec& source, Vec& target, std::array<float, 2>& xy) const noexcept
{
    Vec u {};
    for (int j = 0; j < sourceDims; ++j)
        u[static_cast<size_t> (j)] = (source[static_cast<size_t> (j)] - muA[static_cast<size_t> (j)]) * invSigmaA[static_cast<size_t> (j)];

    xy = { 0.0f, 0.0f };
    target = {};
    for (int i = 0; i < targetDims; ++i)
    {
        const auto& row = T[static_cast<size_t> (i)];
        float v = 0.0f;
        for (int j = 0; j < sourceDims; ++j)
            v += row[static_cast<size_t> (j)] * u[static_cast<size_t> (j)];
        target[static_cast<size_t> (i)] = muB[static_cast<size_t> (i)] + sigmaB[static_cast<size_t> (i)] * v;
        xy[0] += P[0][static_cast<size_t> (i)] * v;
        xy[1] += P[1][static_cast<size_t> (i)] * v;
    }
}

std::array<float, 2> TransformModel::project (const Vec& target) const noexcept
{
    std::array<float, 2> xy {};
    for (int i = 0; i < targetDims; ++i)
    {
        const auto d = static_cast<size_t> (i);
        const float v = (target[d] - muB[d]) / sigmaB[d];
        xy[0] += P[0][d] * v;
        xy[1] += P[1][d] * v;
    }
    return xy;
}

//==============================================================================
SolveResult solveProcrustes (const std::vector<Anchor>& anchors, const SolveOptions& options)
{
    const auto started = std::chrono::steady_clock::now();
    SolveResult result;

    const int n = static_cast<int> (anchors.size());
    const int dA = std::clamp (options.sourceDims, 1, maxDims);
    const int dB = std::clamp (options.targetDims, 1, maxDims);
    result.numAnchors = n;

    if (n < 3)
    {
        result.message = "Capture at least 3 anchors";
        return result;
    }

    // ==== Gather, centre and (optionally) standardise
    Matrix A (dA, n), B (dB, n);
    for (int c = 0; c < n; ++c)
    {
        const auto& anchor = anchors[static_cast<size_t> (c)];
        for (int r = 0; r < dA; ++r)
            A (r, c) = static_cast<double> (anchor.source[static_cast<size_t> (r)]);
        for (int r = 0; r < dB; ++r)
            B (r, c) = static_cast<double> (anchor.target[static_cast<size_t> (r)]);
    }
    if (! A.allFinite() || ! B.allFinite())
    {
        result.message = "An anchor holds an invalid value";
        return result;
    }

    const Vector muA = A.rowwise().mean();
    const Vector muB = B.rowwise().mean();
    Matrix zA = A.colwise() - muA;
    Matrix zB = B.colwise() - muB;

    const Vector sigmaA = options.standardize ? rowSigma (zA) : Vector::Ones (dA);
    const Vector sigmaB = options.standardize ? rowSigma (zB) : Vector::Ones (dB);
    zA = sigmaA.cwiseInverse().asDiagonal() * zA;
    zB = sigmaB.cwiseInverse().asDiagonal() * zB;

    if (zA.norm() < epsilon)
    {
        result.message = "The source anchors are all the same";
        return result;
    }

    // ==== Rank guard: with N anchors the centred data spans at most N - 1
    // dimensions, so anything above that would rotate an unconstrained null
    // space. Work in the top-k principal subspaces instead.
    const int k = std::max (1, std::min ({ options.rank, dA, dB, n - 1 }));
    result.rank = k;

    const bool fullSpace = k == dA && dA == dB;
    const Matrix wA = fullSpace ? Matrix::Identity (dA, dA) : principalAxes (zA, k);
    const Matrix wB = fullSpace ? Matrix::Identity (dB, dB) : principalAxes (zB, k);
    const Matrix zAk = wA.transpose() * zA;
    const Matrix zBk = wB.transpose() * zB;

    // ==== Rotation from the SVD of the cross-covariance
    const Matrix m = zBk * zAk.transpose();
    const Eigen::JacobiSVD<Matrix, Eigen::ComputeFullU | Eigen::ComputeFullV> svd (m);
    Matrix u = svd.matrixU();
    const Matrix& v = svd.matrixV();
    Vector singular = svd.singularValues();

    const double det = (u * v.transpose()).determinant();
    if (options.properRotation && det < 0.0)
    {
        // Flip the axis of the smallest singular value: the closest proper rotation
        u.col (k - 1) *= -1.0;
        singular (k - 1) *= -1.0;
    }
    const Matrix r = u * v.transpose();

    const double normA = zAk.norm();
    const double normB = zBk.norm();
    const double s = normB / (normA + epsilon);

    result.scale = s;
    result.determinant = r.determinant();
    result.rotation.assign (r.data(), r.data() + r.size());
    result.quality = normB > epsilon ? std::clamp (singular.sum() / (normA * normB), 0.0, 1.0) : 0.0;
    result.residual = normB > epsilon ? (zBk - s * r * zAk).norm() / normB : 1.0;

    // ==== The full map in standardised coordinates, and the view
    const Matrix t = s * wB * r * wA.transpose(); // dB x dA
    const Matrix aligned = t * zA;                // each anchor's mapped source, standardised

    const Matrix view = principalAxes (zB, std::min (2, dB)).transpose(); // up to 2 x dB
    Matrix p = Matrix::Zero (2, dB);
    p.topRows (view.rows()) = view;
    const Matrix targetXY = p * zB;
    const Matrix alignedXY = p * aligned;

    auto& model = result.model;
    model.sourceDims = dA;
    model.targetDims = dB;
    for (int i = 0; i < dA; ++i)
    {
        model.muA[static_cast<size_t> (i)] = static_cast<float> (muA (i));
        model.invSigmaA[static_cast<size_t> (i)] = static_cast<float> (1.0 / sigmaA (i));
    }
    for (int i = 0; i < dB; ++i)
    {
        const auto d = static_cast<size_t> (i);
        model.muB[d] = static_cast<float> (muB (i));
        model.sigmaB[d] = static_cast<float> (sigmaB (i));
        for (int j = 0; j < dA; ++j)
            model.T[d][static_cast<size_t> (j)] = static_cast<float> (t (i, j));
        model.P[0][d] = static_cast<float> (p (0, i));
        model.P[1][d] = static_cast<float> (p (1, i));

        if (options.targetIsNormalized)
        {
            model.lo[d] = 0.0f;
            model.hi[d] = 1.0f;
        }
        else
        {
            // The anchors' range, with 10 % headroom either side
            const double lo = B.row (i).minCoeff(), hi = B.row (i).maxCoeff();
            const double margin = std::max (0.1 * (hi - lo), 1.0e-3);
            model.lo[d] = static_cast<float> (lo - margin);
            model.hi[d] = static_cast<float> (hi + margin);
        }
    }

    // A square view around every point, so distances read true
    double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
    for (int c = 0; c < n; ++c)
    {
        for (const Matrix* pts : { &targetXY, &alignedXY })
        {
            minX = std::min (minX, (*pts) (0, c));
            maxX = std::max (maxX, (*pts) (0, c));
            minY = std::min (minY, (*pts) (1, c));
            maxY = std::max (maxY, (*pts) (1, c));
        }
        result.targetPoints.push_back ({ static_cast<float> (targetXY (0, c)), static_cast<float> (targetXY (1, c)) });
        result.alignedPoints.push_back ({ static_cast<float> (alignedXY (0, c)), static_cast<float> (alignedXY (1, c)) });
    }
    const double half = std::max ({ 0.5 * (maxX - minX), 0.5 * (maxY - minY), 1.0e-3 }) * 1.2;
    model.viewCentre = { static_cast<float> (0.5 * (minX + maxX)), static_cast<float> (0.5 * (minY + maxY)) };
    model.viewHalfSize = { static_cast<float> (half), static_cast<float> (half) };

    model.valid = std::isfinite (s) && t.allFinite();
    result.ok = model.valid;
    result.solveMicros = std::chrono::duration<double, std::micro> (std::chrono::steady_clock::now() - started).count();
    result.message = result.ok ? "Solved" : "The solve produced invalid numbers";
    return result;
}

} // namespace procrustes
