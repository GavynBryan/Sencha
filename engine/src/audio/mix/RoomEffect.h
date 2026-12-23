#pragma once

#include "EchoTap.h"
#include "LinearRamp.h"
#include "LowPassFilter.h"
#include "RingingTail.h"

#include <audio/LowPass.h>
#include <audio/RoomSound.h>

#include <cstdint>
#include <span>

// Adds a room's echo and ringing to a mix. The echo rings too.
class RoomEffect
{
public:
    static constexpr float kLongestEchoSeconds = 1.0f; // a wall 170 m away

    explicit RoomEffect(float sampleRate);

    void SetRoom(const RoomSound& room);
    // How all of it is heard, what is already ringing included.
    void SetLevel(float gain, float lowPassHz);
    // `sent` is one frame for each two samples of `stereo`.
    void AddTo(std::span<float> stereo, std::span<const float> sent);

private:
    float SampleRate;
    RingingTail Ringing;
    EchoTap Echo;
    LinearRamp Gain{ 1.0f };
    LinearRamp FilterCoefficient;
    LowPassFilter FilterLeft;
    LowPassFilter FilterRight;
};
