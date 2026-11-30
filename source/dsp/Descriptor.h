/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include <array>
#include <cstddef>

namespace procrustes
{

/** Every descriptor and control vector has room for this many dimensions. */
inline constexpr int maxDims = 16;

/** MFCCs 1..13 (c0, the overall level, is left out: loudness is not timbre). */
inline constexpr int numMfcc = 13;

/** Spectral centroid, spread and flatness follow the MFCCs when enabled. */
inline constexpr int numSpectralExtras = 3;

/** The spectral extras are 0..1; this brings them to the MFCCs' scale. */
inline constexpr float spectralExtrasScale = 10.0f;

using Vec = std::array<float, maxDims>;

/** Descriptor dimensions in use: 13 MFCCs, or 16 with the spectral extras. */
inline constexpr int descriptorDims (bool withSpectralExtras) noexcept
{
    return withSpectralExtras ? numMfcc + numSpectralExtras : numMfcc;
}

/** Which kind of target the anchors pair the source with. */
enum class TargetMode
{
    sidechain = 0,  // Mode A: the timbre descriptors of the sidechain audio
    parameters = 1  // Mode B: a vector of normalised control values (0..1)
};

} // namespace procrustes
