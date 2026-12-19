#pragma once

#include <algorithm>

namespace ae {

// Turns variable frame times into a whole number of fixed-length steps.
//
// Gameplay and physics behave the same at any frame rate only if they always
// advance by the same dt. Each frame, advance() adds the real time that passed
// and returns how many fixed steps fit; the remainder carries over to the next
// frame. At 144 FPS most frames run 0 steps and some run 1; at 30 FPS each
// frame runs 2.
//
// alpha() is how far we are between the last step and the next (0..1).
// Rendering can use it to blend between the previous and current state so
// motion looks smooth even when the frame rate and step rate differ.
//
// See "Fix Your Timestep!" by Glenn Fiedler for the classic explanation.
class FixedTimestep {
public:
    explicit FixedTimestep(double step = 1.0 / 60.0, int maxSteps = 8) : m_step(step), m_maxSteps(maxSteps) {}

    // Returns how many fixed steps to run for a frame that took `seconds`.
    int advance(double seconds) {
        m_accumulator += seconds > 0.0 ? seconds : 0.0;
        int steps = static_cast<int>(m_accumulator / m_step);
        if (steps > m_maxSteps) {
            // A very long frame (a breakpoint, loading, dragging the window).
            // Catching up fully would make the next frame even longer, the
            // "spiral of death", so drop the backlog and start fresh.
            steps = m_maxSteps;
            m_accumulator = 0.0;
        } else {
            m_accumulator -= steps * m_step;
        }
        return steps;
    }

    double step() const { return m_step; }
    float alpha() const { return std::min(static_cast<float>(m_accumulator / m_step), 1.0f); }
    void reset() { m_accumulator = 0.0; }

private:
    double m_step;
    int m_maxSteps;
    double m_accumulator = 0.0;
};

}  // namespace ae
