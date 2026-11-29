#pragma once
// Keyboard + gamepad come from the game's input events (via SKSE Menu Framework's callback);
// mouse comes from ImGui. Render reads these once per frame.

namespace Input
{
    inline std::atomic<bool>  usingGamepad{ false };
    inline std::atomic<int>   holdDir{ 0 };       // -1 / 0 / +1 from arrows or d-pad
    inline std::atomic<int>   pendingSteps{ 0 };  // single presses not yet applied
    inline std::atomic<float> stickX{ 0.0f };
    inline std::atomic<bool>  confirmPressed{ false };
    inline std::atomic<bool>  backPressed{ false };

    void Reset();
    bool __stdcall OnInput(RE::InputEvent* e);
}
