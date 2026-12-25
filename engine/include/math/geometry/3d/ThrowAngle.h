#pragma once

// How to throw something so that it comes down through a point.
struct ThrowAngle
{
    // Radians from level.
    float Pitch = 0.0f;
    // Until it passes the point, or comes down on the way to one out of reach.
    float Seconds = 0.0f;
};

// The flatter of the two throws at `speed` that pass a point `level` metres off and `rise` metres up, with `gravity`
// pulling it down, or lifting it when negative. Out of reach, the throw that goes furthest that way. `speed` is above zero.
[[nodiscard]] ThrowAngle ThrowAngleTo(float level, float rise, float speed, float gravity);
