/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include <yup_gui/yup_gui.h>

#include <array>
#include <cmath>

namespace procrustes::theme
{

// Ink-dark panels; warm for the source instrument, cool for the target
inline constexpr yup::Color background { 0xff0e1016 };
inline constexpr yup::Color panel { 0xff151821 };
inline constexpr yup::Color panelRaised { 0xff1d212d };
inline constexpr yup::Color hairline { 0xff2a2f3d };
inline constexpr yup::Color track { 0xff2c3241 };
inline constexpr yup::Color text { 0xffe8ebf2 };
inline constexpr yup::Color dim { 0xff9aa2b4 };
inline constexpr yup::Color faint { 0xff5c6477 };
inline constexpr yup::Color source { 0xffff7a45 };  // the live instrument
inline constexpr yup::Color target { 0xff5fd3e0 };  // the target manifold
inline constexpr yup::Color good { 0xffb4e05a };
inline constexpr yup::Color warn { 0xffffc145 };
inline constexpr yup::Color bad { 0xffff5f8f };
inline constexpr yup::Color violet { 0xff9a7cff };

/** A colour per output, along a spectrum, so meter n always looks the same. */
inline yup::Color outputColor (int index)
{
    static constexpr std::array<yup::uint32, 8> colors { 0xffff7a45, 0xffffc145, 0xffb4e05a, 0xff4fd6a8,
                                                         0xff5fb4ff, 0xff9a7cff, 0xffe46cf0, 0xffff5f8f };
    return yup::Color (colors[static_cast<size_t> (((index % 8) + 8) % 8)]);
}

inline yup::Font font (float height)
{
    return yup::ApplicationTheme::getGlobalTheme()->getDefaultFont().withHeight (height);
}

inline void drawText (yup::Graphics& g, const yup::String& label, const yup::Font& f,
                      yup::Rectangle<float> area, yup::Color color,
                      yup::Justification justification = yup::Justification::center)
{
    if (label.isEmpty() || area.getWidth() <= 1.0f || area.getHeight() <= 1.0f)
        return;
    g.setFillColor (color);
    g.fillFittedText (label, f, area, justification);
}

inline constexpr float pi = 3.14159265358979f;

} // namespace procrustes::theme
