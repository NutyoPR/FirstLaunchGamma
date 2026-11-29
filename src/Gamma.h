#pragma once
// The game's own brightness setting: fGamma:Display in SkyrimPrefs.ini
// (Settings > Display > Brightness). Skyrim's ISHDR pass does saturate(x) then pow(x, 1/fGamma)
// into an 8-bit UNORM target, so HIGHER = BRIGHTER. Writing data.f applies live.

namespace Gamma
{
    bool  Init();
    bool  Available();
    float Get();
    void  Set(float g);
    void  Save();

    // What the game outputs (0..1) for a pre-gamma value x at gamma g.
    inline float Apply(float x, float g) { return std::pow(std::clamp(x, 0.0f, 1.0f), 1.0f / g); }
}
