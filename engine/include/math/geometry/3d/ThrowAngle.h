#pragma once

// How to throw something so that it comes down through a point.
struct ThrowAngle
{
    // Radians from level.
    float Pitch = 0.0f;
    // Until it passes the point.
    float Seconds = 0.0f;
};

// The flatter of the two throws at `speed` that pass a point `level` metres off and `rise` metres up, with `gravity`
// pulling it down. Out of reach, a throw that goes about as far that way as it can. `speed` is above zero.
[[nodiscard]] ThrowAngle ThrowAngleTo(float level, float rise, float speed, float gravity);
