#include "Input.h"
#include "Screen.h"
#include "SKSEMenuFramework.h"

namespace Input
{
    namespace
    {
        // DirectInput scan codes / XInput button masks as Skyrim reports them
        constexpr std::uint32_t kKeyEsc = 0x01, kKeyLeft = 0xCB, kKeyRight = 0xCD, kKeyEnter = 0x1C, kKeyPadEnter = 0x9C;
        constexpr std::uint32_t kPadLeft = 0x0004, kPadRight = 0x0008, kPadA = 0x1000, kPadB = 0x2000;
        constexpr float         kDeadzone = 0.25f;
    }

    void Reset()
    {
        holdDir = 0;
        pendingSteps = 0;
        stickX = 0.0f;
        confirmPressed = false;
        backPressed = false;
    }

    bool __stdcall OnInput(RE::InputEvent* e)
    {
        if (!e) {
            return false;
        }
        const auto device = e->GetDevice();
        const bool isStick = e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick;
        auto       btn = e->AsButtonEvent();

        // switch hint glyphs only on deliberate input (an idle pad keeps sending ~0 stick events)
        if (device == RE::INPUT_DEVICE::kGamepad) {
            if (isStick) {
                auto st = static_cast<RE::ThumbstickEvent*>(e);
                if (std::abs(st->xValue) > kDeadzone || std::abs(st->yValue) > kDeadzone) usingGamepad = true;
            } else if (btn && btn->IsPressed()) {
                usingGamepad = true;
            }
        } else if ((device == RE::INPUT_DEVICE::kKeyboard || device == RE::INPUT_DEVICE::kMouse) && btn && btn->IsPressed()) {
            usingGamepad = false;
        }

        if (!Screen::AcceptsInput()) {
            return false;
        }
        if (auto mainWin = SKSEMenuFramework::GetMainWindow(); mainWin && mainWin->IsOpen) {
            return false;  // never steal input from SMF's own menu
        }

        if (isStick) {
            auto st = static_cast<RE::ThumbstickEvent*>(e);
            if (st->IsLeft()) {
                stickX = st->xValue;
            }
            return true;
        }
        if (!btn) {
            return false;
        }

        const auto code = btn->GetIDCode();
        const bool kb = device == RE::INPUT_DEVICE::kKeyboard, pad = device == RE::INPUT_DEVICE::kGamepad;
        int        dir = 0;
        if ((kb && code == kKeyLeft) || (pad && code == kPadLeft)) dir = -1;
        if ((kb && code == kKeyRight) || (pad && code == kPadRight)) dir = +1;
        if (dir != 0) {
            if (btn->IsDown()) {
                pendingSteps += dir;
                holdDir = dir;
            } else if (btn->IsUp() && holdDir.load() == dir) {
                holdDir = 0;
            }
            return true;
        }
        if (btn->IsDown()) {
            if ((kb && (code == kKeyEnter || code == kKeyPadEnter)) || (pad && code == kPadA)) {
                confirmPressed = true;
                return true;
            }
            if ((kb && code == kKeyEsc) || (pad && code == kPadB)) {
                backPressed = true;
                return true;
            }
        }
        return false;
    }
}
