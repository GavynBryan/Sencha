#pragma once

// How much quieter something becomes. The highs are what is left sounding dull.
struct AcousticLoss
{
    float Decibels = 0.0f;
    float HighDecibels = 0.0f;

    friend AcousticLoss operator+(const AcousticLoss& a, const AcousticLoss& b)
    {
        return { a.Decibels + b.Decibels, a.HighDecibels + b.HighDecibels };
    }
    friend AcousticLoss operator-(const AcousticLoss& a, const AcousticLoss& b)
    {
        return { a.Decibels - b.Decibels, a.HighDecibels - b.HighDecibels };
    }
    friend bool operator==(const AcousticLoss&, const AcousticLoss&) = default;
};

// What going through something solid takes that stops `decibels` of the whole. It stops the highs more.
[[nodiscard]] inline AcousticLoss LossThroughSolid(float decibels)
{
    constexpr float kHighs = 1.5f;
    return { .Decibels = decibels, .HighDecibels = decibels * kHighs };
}
