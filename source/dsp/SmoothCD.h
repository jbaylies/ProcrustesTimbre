/*
    ProcrustesTimbre - real-time orthogonal Procrustes timbre mapping
    Copyright (c) 2026 ProcrustesTimbre contributors. MIT License, see LICENSE.
*/

#pragma once

#include <cmath>

namespace procrustes
{

/** A critically damped spring-mass-damper that follows a target: no
    overshoot from rest, no zipper steps, and a velocity that stays
    continuous when the target jumps.

    step() integrates the exact solution over dt with the target held, so it
    is stable for any step size (frames can be much longer than tau). Tau is
    the time a step from rest takes to cover 63 % of the way. */
class SmoothCD
{
public:
    /** The natural frequency is chosen so 1 - (1 + w t) e^{-w t} = 0.632 at t = tau. */
    static constexpr double omegaTimesTau = 2.146;

    void reset (double value) noexcept
    {
        position = value;
        velocity = 0.0;
    }

    double step (double target, double dt, double tau) noexcept
    {
        if (! (tau > 0.0) || ! (dt > 0.0))
        {
            reset (target);
            return position;
        }

        const double w = omegaTimesTau / tau;
        const double e = position - target;
        const double decay = std::exp (-w * dt);
        const double c = velocity + w * e;
        position = target + (e + c * dt) * decay;
        velocity = (velocity - w * c * dt) * decay;
        return position;
    }

    double getValue() const noexcept { return position; }

private:
    double position = 0.0;
    double velocity = 0.0;
};

} // namespace procrustes
