// First Launch Gamma — modern-style brightness calibration screen for Skyrim SE/AE.
// Opens over the main menu on first launch, drives the game's own fGamma:Display setting,
// and saves it to SkyrimPrefs.ini. Re-openable from the SKSE Menu Framework menu.
//
// Skyrim's ISHDR pass applies saturate() then pow(x, 1/fGamma) into an 8-bit UNORM target,
// so a HIGHER fGamma is BRIGHTER (0.6 darkest .. 1.4 brightest, 1.0 vanilla default).

#include "SKSEMenuFramework.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <format>
#include <string>

namespace logger = SKSE::log;
namespace IG = ImGuiMCP;
namespace DL = ImGuiMCP::ImDrawListManager;

// ---------------------------------------------------------------------------
// Config  (<game dir>/Data/SKSE/Plugins/FirstLaunchGamma.ini)
// ---------------------------------------------------------------------------
namespace Config
{
    inline constexpr const wchar_t* kSection = L"General";

    inline bool  completed = false;
    inline float minGamma = 0.6f;  // vanilla Brightness slider range
    inline float maxGamma = 1.4f;

    inline const std::wstring& Path()
    {
        static const std::wstring path = [] {
            wchar_t exe[MAX_PATH * 4]{};
            GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
            return (std::filesystem::path(exe).parent_path() / L"Data" / L"SKSE" / L"Plugins" / L"FirstLaunchGamma.ini").wstring();
        }();
        return path;
    }

    inline float ReadFloat(const wchar_t* key, float def)
    {
        wchar_t buf[64]{};
        GetPrivateProfileStringW(kSection, key, L"", buf, static_cast<DWORD>(std::size(buf)), Path().c_str());
        try {
            return buf[0] ? std::stof(buf) : def;
        } catch (...) {
            return def;
        }
    }

    inline void Load()
    {
        const auto& p = Path();
        completed = GetPrivateProfileIntW(kSection, L"bCompleted", 0, p.c_str()) != 0;
        minGamma = std::max(0.05f, ReadFloat(L"fMinGamma", 0.6f));
        maxGamma = std::max(0.05f, ReadFloat(L"fMaxGamma", 1.4f));
        if (minGamma >= maxGamma) {
            minGamma = 0.6f;
            maxGamma = 1.4f;
        }
        logger::info("Config: completed={} range=[{:.2f},{:.2f}]", completed, minGamma, maxGamma);
    }

    inline void MarkCompleted()
    {
        completed = true;
        if (!WritePrivateProfileStringW(kSection, L"bCompleted", L"1", Path().c_str())) {
            logger::error("Couldn't write bCompleted to FirstLaunchGamma.ini (error {})", GetLastError());
        }
    }
}

// ---------------------------------------------------------------------------
// Game gamma setting (fGamma:Display — same value as Settings > Display > Brightness;
// changing data.f applies live)
// ---------------------------------------------------------------------------
namespace Gamma
{
    inline RE::Setting* setting = nullptr;

    inline bool Init()
    {
        if (auto ini = RE::INIPrefSettingCollection::GetSingleton()) {
            setting = ini->GetSetting("fGamma:Display");
        }
        if (!setting) {
            logger::error("fGamma:Display not found");
        }
        return setting != nullptr;
    }

    inline float Get() { return setting ? setting->GetFloat() : 1.0f; }
    inline void  Set(float g) { if (setting) setting->data.f = g; }

    inline void Save()
    {
        if (auto ini = RE::INIPrefSettingCollection::GetSingleton()) {
            ini->WriteAllSettings();
            logger::info("Wrote fGamma={:.3f} to SkyrimPrefs.ini (fails silently if the file is read-only)", Get());
        }
    }
}

// ---------------------------------------------------------------------------
// Input (keyboard + gamepad come from the game's input events, mouse from ImGui)
// ---------------------------------------------------------------------------
namespace Input
{
    inline std::atomic<bool>  usingGamepad{ false };
    inline std::atomic<int>   holdDir{ 0 };        // -1 / 0 / +1 from arrows or d-pad
    inline std::atomic<int>   pendingSteps{ 0 };   // single presses not yet applied
    inline std::atomic<float> stickX{ 0.0f };      // left stick X
    inline std::atomic<bool>  confirmPressed{ false };
    inline float              holdTime = 0.0f;     // render-side

    inline void Reset()
    {
        holdDir = 0;
        pendingSteps = 0;
        stickX = 0.0f;
        confirmPressed = false;
        holdTime = 0.0f;
    }

    // DirectInput scan codes / XInput button masks as used by Skyrim
    inline constexpr std::uint32_t kKeyLeft = 0xCB, kKeyRight = 0xCD, kKeyEnter = 0x1C, kKeyPadEnter = 0x9C;
    inline constexpr std::uint32_t kPadLeft = 0x0004, kPadRight = 0x0008, kPadA = 0x1000;

    bool __stdcall OnInput(RE::InputEvent* e);  // defined after Calibration
}

// ---------------------------------------------------------------------------
// Calibration screen
// ---------------------------------------------------------------------------
namespace Calibration
{
    inline MENU_WINDOW window = nullptr;
    inline std::atomic<bool> active{ false };   // we opened it and haven't resolved it yet
    inline std::atomic<bool> closing{ false };  // fading out after Confirm
    inline float       gamma = 1.0f;      // slider value (actual fGamma)
    inline float       original = 1.0f;   // fGamma at open (restored if closed externally)
    inline float       time = 0.0f;       // seconds since open
    inline float       fadeOut = -1.0f;   // >= 0 while fading out after Confirm
    inline int         frames = 0;

    inline constexpr float kFadeIn = 0.35f;
    inline constexpr float kFadeOut = 0.6f;

    // Symbol level (game output before gamma). Renders as exactly 5/255 at fGamma 1.0:
    // the PLUGE near-black step (~2%). On a correctly set up display it's barely visible at
    // vanilla 1.0; displays that crush blacks need more. For reference, The Witcher 3's
    // logo measured 3/255 at a user's chosen "barely visible" setting.
    inline constexpr float kSymbolLevel = 5.0f / 255.0f;
    // Like The Witcher 3, the WHOLE screen goes through the gamma curve, not just the symbol:
    // surround, ring and line move with the slider, so eye adaptation matches what the game will
    // look like. Values are game output before gamma; at fGamma 1.0 they render exactly as Witcher's
    // default (surround 130, line 87).
    inline constexpr float kSurround = 130.0f / 255.0f;
    inline constexpr float kLine = 87.0f / 255.0f;
    inline constexpr float kHint = 25.0f / 255.0f;

    // Exactly the game's math: saturate, pow(x, 1/fGamma), 8-bit UNORM. ImGui writes raw bytes to
    // the same target (verified on screen), so this shows what the game would actually output.
    inline float Apply(float x, float g) { return std::pow(std::clamp(x, 0.0f, 1.0f), 1.0f / g); }
    inline float gammaNow() { return gamma; }

    inline IG::ImU32 Grey(float v, float a = 1.0f)
    {
        const auto c = static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        return IM_COL32(c, c, c, static_cast<int>(a * 255.0f));
    }
    inline IG::ImU32   Grey8(int c, float a = 1.0f) { return IM_COL32(c, c, c, static_cast<int>(a * 255.0f)); }
    // A colour that goes through the game's gamma at the current slider value.
    inline IG::ImU32   G(float x, float a = 1.0f) { return Grey(Apply(x, gammaNow()), a); }
    inline IG::ImVec2  V(float x, float y) { return IG::ImVec2{ x, y }; }
    inline float       Smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

    inline void SetGamma(float g)
    {
        gamma = std::clamp(g, Config::minGamma, Config::maxGamma);
        Gamma::Set(gamma);
    }

    // ---- Fonts: shipped at fixed pixel sizes and only ever scaled DOWN, so text stays sharp ----
    struct FontSize { const char* name; float px; };
    inline constexpr FontSize kFonts[] = {
        { "FirstLaunchGamma-30", 30.0f }, { "FirstLaunchGamma-40", 40.0f }, { "FirstLaunchGamma-60", 60.0f }, { "FirstLaunchGamma-80", 80.0f }
    };
    inline bool fontPushed = false;

    inline void PushFontPx(float px)
    {
        const FontSize* pick = &kFonts[std::size(kFonts) - 1];
        for (auto& f : kFonts) {
            if (f.px >= px - 0.5f) { pick = &f; break; }
        }
        auto before = IG::GetFont();
        SKSEMenuFramework::PushFont(pick->name);
        fontPushed = IG::GetFont() != before;
        IG::SetWindowFontScale(fontPushed ? std::min(1.0f, px / pick->px) : px / IG::GetFontSize());
    }
    inline void PopFontPx()
    {
        IG::SetWindowFontScale(1.0f);
        if (fontPushed) {
            FontAwesome::Pop();
            fontPushed = false;
        }
    }

    inline void TextAt(IG::ImVec2 center, const char* text, IG::ImU32 col)
    {
        const auto ts = IG::CalcTextSize(text);
        IG::SetCursorScreenPos(V(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f));
        IG::PushStyleColor(IG::ImGuiCol_Text, col | IM_COL32_A_MASK);  // style Alpha already fades text
        IG::TextUnformatted(text);
        IG::PopStyleColor();
    }

    // Original emblem (not any game's logo): ring, diamond, four ticks.
    inline void DrawEmblem(IG::ImDrawList* dl, IG::ImVec2 c, float r, IG::ImU32 col)
    {
        DL::AddCircle(dl, c, r, col, 96, r * 0.10f);
        const float d = r * 0.62f;
        DL::AddQuadFilled(dl, V(c.x, c.y - d), V(c.x + d * 0.6f, c.y), V(c.x, c.y + d), V(c.x - d * 0.6f, c.y), col);
        const float t0 = r * 0.74f, t1 = r * 0.95f, th = r * 0.07f;
        DL::AddLine(dl, V(c.x, c.y - t0), V(c.x, c.y - t1), col, th);
        DL::AddLine(dl, V(c.x, c.y + t0), V(c.x, c.y + t1), col, th);
        DL::AddLine(dl, V(c.x - t0, c.y), V(c.x - t1, c.y), col, th);
        DL::AddLine(dl, V(c.x + t0, c.y), V(c.x + t1, c.y), col, th);
    }

    // A key / button cap: outlined rounded box (keyboard) or circle (gamepad face button).
    // Returns the right edge x. `arrow` = -1/+1 draws a triangle instead of text.
    inline float KeyCap(IG::ImDrawList* dl, float x, float cy, float h, const char* label, int arrow, bool round, float a)
    {
        const IG::ImU32 col = G(kHint, a);
        if (round) {
            const float r = h * 0.5f;
            DL::AddCircle(dl, V(x + r, cy), r, col, 32, h * 0.07f);
            TextAt(V(x + r, cy), label, col);
            return x + h;
        }
        const float w = arrow ? h : std::max(h, IG::CalcTextSize(label).x + h * 0.6f);
        DL::AddRect(dl, V(x, cy - h * 0.5f), V(x + w, cy + h * 0.5f), col, h * 0.15f, 0, h * 0.07f);
        if (arrow) {
            const float s = h * 0.22f, mx = x + w * 0.5f;
            if (arrow < 0) DL::AddTriangleFilled(dl, V(mx - s, cy), V(mx + s, cy - s), V(mx + s, cy + s), col);
            else           DL::AddTriangleFilled(dl, V(mx + s, cy), V(mx - s, cy - s), V(mx - s, cy + s), col);
        } else {
            TextAt(V(x + w * 0.5f, cy), label, col);
        }
        return x + w;
    }

    inline void Open()
    {
        if (!Gamma::setting) {
            Gamma::Init();
        }
        if (!window || !Gamma::setting) {
            return;
        }
        original = Gamma::Get();
        gamma = std::clamp(original, Config::minGamma, Config::maxGamma);
        time = 0.0f;
        fadeOut = -1.0f;
        frames = 0;
        Input::Reset();
        closing = false;
        active = true;
        window->IsOpen = true;
        logger::info("Calibration opened (fGamma={:.3f})", original);
    }

    inline void Confirm()
    {
        SetGamma(gamma);
        Gamma::Save();
        Config::MarkCompleted();
        fadeOut = 0.0f;  // window closes when the fade finishes
        closing = true;
        Input::Reset();
        logger::info("Calibration confirmed: fGamma={:.3f}", gamma);
    }

    // SMF closed the window by itself (hotkey / Esc): put the old value back, ask again next launch.
    inline void CheckExternalClose()
    {
        if (active && window && !window->IsOpen) {
            active = false;
            Input::Reset();
            if (!closing) {
                Gamma::Set(original);
                logger::info("Calibration window closed externally, fGamma restored to {:.3f}", original);
            }
        }
    }

    void __stdcall Render()
    {
        auto&       io = *IG::GetIO();
        const float dt = std::clamp(io.DeltaTime, 0.0f, 0.1f);
        time += dt;
        ++frames;

        // ---- input -> gamma ----
        if (fadeOut < 0.0f && frames > 5) {
            const float range = Config::maxGamma - Config::minGamma;
            const float step = 0.01f;
            if (int n = Input::pendingSteps.exchange(0); n != 0) {
                SetGamma(gamma + n * step);
            }
            if (int dir = Input::holdDir.load(); dir != 0) {
                Input::holdTime += dt;
                if (Input::holdTime > 0.35f) {
                    SetGamma(gamma + dir * range * 0.5f * dt);
                }
            } else {
                Input::holdTime = 0.0f;
            }
            if (float sx = Input::stickX.load(); std::abs(sx) > 0.25f) {
                SetGamma(gamma + sx * range * 0.6f * dt);
            }
            if (std::abs(io.MouseDelta.x) + std::abs(io.MouseDelta.y) > 2.0f) {
                Input::usingGamepad = false;
            }
        }
        const bool confirmKey = Input::confirmPressed.exchange(false) && frames > 5;

        // ---- fade ----
        float alpha = Smooth(time / kFadeIn);
        if (fadeOut >= 0.0f) {
            fadeOut += dt;
            alpha = std::min(alpha, 1.0f - Smooth(fadeOut / kFadeOut));
            if (fadeOut >= kFadeOut) {
                active = false;
                window->IsOpen = false;
                return;
            }
        }

        auto        vp = IG::GetMainViewport();
        const float W = vp->Size.x, H = vp->Size.y, X = vp->Pos.x, Y = vp->Pos.y;
        const float u = H / 1440.0f;  // layout unit (designed at 1440p)
        const float cx = X + W * 0.5f;

        IG::SetNextWindowPos(vp->Pos, IG::ImGuiCond_Always);
        IG::SetNextWindowSize(vp->Size, IG::ImGuiCond_Always);
        IG::PushStyleVar(IG::ImGuiStyleVar_Alpha, alpha);
        IG::PushStyleColor(IG::ImGuiCol_WindowBg, G(kSurround));
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowRounding, 0.0f);
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowBorderSize, 0.0f);
        IG::Begin("##FirstLaunchGamma", nullptr,
            IG::ImGuiWindowFlags_NoDecoration | IG::ImGuiWindowFlags_NoMove | IG::ImGuiWindowFlags_NoSavedSettings |
                IG::ImGuiWindowFlags_NoNav | IG::ImGuiWindowFlags_NoScrollWithMouse);
        auto dl = IG::GetWindowDrawList();

        // ---- black disc + symbol ----
        const IG::ImVec2 dc = V(cx, Y + 478 * u);
        const float      dr = 375 * u;
        DL::AddCircleFilled(dl, dc, dr, Grey8(0, alpha), 128);
        DL::AddCircle(dl, dc, dr - 14 * u, G(kSurround, alpha), 128, 5 * u);
        DrawEmblem(dl, dc, dr * 0.62f, Grey(Apply(kSymbolLevel, gamma), alpha));

        // ---- grey step wedge (16 steps, through the same gamma) ----
        const float wy0 = Y + 963 * u, wy1 = Y + 1067 * u, ww = 866 * u, wx0 = cx - ww * 0.5f;
        DL::AddRectFilled(dl, V(wx0 - 4 * u, wy0 - 4 * u), V(wx0 + ww + 4 * u, wy1 + 4 * u), Grey8(0, alpha), 0, 0);
        for (int i = 0; i < 16; ++i) {
            const float x0 = wx0 + ww * i / 16.0f, x1 = wx0 + ww * (i + 1) / 16.0f;
            DL::AddRectFilled(dl, V(x0, wy0), V(x1, wy1), Grey(Apply(i / 15.0f, gamma), alpha), 0, 0);
        }

        // ---- slider: line + triangle marker (mouse drag anywhere on it) ----
        const float ly = Y + 1108 * u, lw = 894 * u, lx0 = cx - lw * 0.5f;
        DL::AddLine(dl, V(lx0, ly), V(lx0 + lw, ly), G(kLine, alpha), 2 * u);
        DL::AddLine(dl, V(cx, ly - 8 * u), V(cx, ly + 8 * u), G(kLine, alpha), 2 * u);  // 1.00 tick
        IG::SetCursorScreenPos(V(lx0 - 20 * u, ly - 30 * u));
        IG::InvisibleButton("##gammaslider", V(lw + 40 * u, 60 * u));
        if (IG::IsItemActive() && fadeOut < 0.0f) {
            const float t = std::clamp((IG::GetMousePos().x - lx0) / lw, 0.0f, 1.0f);
            SetGamma(Config::minGamma + t * (Config::maxGamma - Config::minGamma));
            Input::usingGamepad = false;
        }
        const float mt = (gamma - Config::minGamma) / (Config::maxGamma - Config::minGamma);
        const float mx = lx0 + mt * lw, ts = 16 * u;
        DL::AddTriangleFilled(dl, V(mx, ly - ts * 1.6f), V(mx - ts, ly + ts * 0.15f), V(mx + ts, ly + ts * 0.15f), Grey8(0, alpha));

        // ---- text ----
        const float body = 40 * u;
        PushFontPx(body * 0.75f);
        TextAt(V(mx, ly + 34 * u), std::format("{:.2f}", gamma).c_str(), G(kHint, alpha));
        PopFontPx();

        PushFontPx(body);
        TextAt(V(cx, Y + 1182 * u), "Move the slider until the symbol is barely visible.", Grey8(0, alpha));
        PopFontPx();

        // ---- controls hint (switches with the last used device) ----
        bool       clickedConfirm = false;
        const float hh = 44 * u, hy = Y + 1320 * u;
        PushFontPx(body * 0.8f);
        {
            const bool  pad = Input::usingGamepad.load();
            const char* adjust = "Adjust";
            const char* confirm = "Confirm";
            const float gap = 12 * u, groupGap = 56 * u;
            // measure
            const float capsW = hh * 2 + 4 * u;
            const float confirmCapW = pad ? hh : std::max(hh, IG::CalcTextSize("Enter").x + hh * 0.6f);
            const float total = capsW + gap + IG::CalcTextSize(adjust).x + groupGap + confirmCapW + gap + IG::CalcTextSize(confirm).x;
            float x = cx - total * 0.5f;
            x = KeyCap(dl, x, hy, hh, "", -1, false, alpha) + 4 * u;
            x = KeyCap(dl, x, hy, hh, "", +1, false, alpha) + gap;
            TextAt(V(x + IG::CalcTextSize(adjust).x * 0.5f, hy), adjust, G(kHint, alpha));
            x += IG::CalcTextSize(adjust).x + groupGap;
            const float cx0 = x;
            x = pad ? KeyCap(dl, x, hy, hh, "A", 0, true, alpha) : KeyCap(dl, x, hy, hh, "Enter", 0, false, alpha);
            x += gap;
            TextAt(V(x + IG::CalcTextSize(confirm).x * 0.5f, hy), confirm, G(kHint, alpha));
            x += IG::CalcTextSize(confirm).x;
            // the confirm hint doubles as a clickable button
            IG::SetCursorScreenPos(V(cx0 - 8 * u, hy - hh * 0.5f - 8 * u));
            if (IG::InvisibleButton("##confirm", V(x - cx0 + 16 * u, hh + 16 * u)) && fadeOut < 0.0f) {
                clickedConfirm = true;
            }
            if (IG::IsItemHovered() && fadeOut < 0.0f) {
                DL::AddLine(dl, V(cx0, hy + hh * 0.5f + 6 * u), V(x, hy + hh * 0.5f + 6 * u), G(kHint, alpha), 2 * u);
            }
        }
        PopFontPx();

        IG::End();
        IG::PopStyleVar(3);
        IG::PopStyleColor();

        if ((clickedConfirm || confirmKey) && fadeOut < 0.0f) {
            Confirm();
        }
    }

    // Runs every SMF frame: catches the window being closed by SMF itself (hotkey / Esc).
    void __stdcall OnFrameworkEvent(SKSEMenuFramework::Model::EventType type)
    {
        if (type == SKSEMenuFramework::Model::kOpenMenu && active && !closing && window) {
            window->IsOpen = false;  // CheckExternalClose restores the old value
        }
        if (type == SKSEMenuFramework::Model::kBeforeRender || type == SKSEMenuFramework::Model::kCloseMenu ||
            type == SKSEMenuFramework::Model::kOpenMenu) {
            CheckExternalClose();
        }
    }

    // Entry in the SKSE Menu Framework menu so it can be re-run.
    void __stdcall RenderSection()
    {
        IG::Text("Brightness (fGamma): %.2f", Gamma::Get());
        if (IG::Button("Open calibration screen")) {
            if (auto mainWin = SKSEMenuFramework::GetMainWindow()) {
                mainWin->IsOpen = false;
            }
            Open();
        }
    }
}

bool __stdcall Input::OnInput(RE::InputEvent* e)
{
    if (!e) {
        return false;
    }
    const auto device = e->GetDevice();
    const bool isStick = e->GetEventType() == RE::INPUT_EVENT_TYPE::kThumbstick;
    auto       btn = e->AsButtonEvent();

    // Device switch only on deliberate input (an idle pad keeps sending ~0 stick events)
    if (device == RE::INPUT_DEVICE::kGamepad) {
        if (isStick) {
            auto st = static_cast<RE::ThumbstickEvent*>(e);
            if (std::abs(st->xValue) > 0.25f || std::abs(st->yValue) > 0.25f) usingGamepad = true;
        } else if (btn && btn->IsPressed()) {
            usingGamepad = true;
        }
    } else if (device == RE::INPUT_DEVICE::kKeyboard && btn && btn->IsPressed()) {
        usingGamepad = false;
    }

    if (!Calibration::active || Calibration::closing) {
        return false;
    }
    if (auto mainWin = SKSEMenuFramework::GetMainWindow(); mainWin && mainWin->IsOpen) {
        return false;  // don't steal input from SMF's own menu
    }

    if (isStick) {
        auto stick = static_cast<RE::ThumbstickEvent*>(e);
        if (stick->IsLeft()) {
            stickX = stick->xValue;
        }
        return true;
    }

    if (btn) {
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
        if (btn->IsDown() && ((kb && (code == kKeyEnter || code == kKeyPadEnter)) || (pad && code == kPadA))) {
            confirmPressed = true;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Open on first main menu
// ---------------------------------------------------------------------------
class MenuWatcher : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
    static MenuWatcher* Get()
    {
        static MenuWatcher instance;
        return &instance;
    }

    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* e, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (!e) {
            return RE::BSEventNotifyControl::kContinue;
        }
        Calibration::CheckExternalClose();
        if (e->opening && e->menuName == RE::MainMenu::MENU_NAME && !Config::completed && !shown) {
            shown = true;
            Calibration::Open();
        }
        return RE::BSEventNotifyControl::kContinue;
    }

private:
    bool shown = false;
};

static void SetupLog()
{
    auto dir = logger::log_directory();
    if (!dir) {
        return;
    }
    auto path = *dir / "FirstLaunchGamma.log";
    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
    auto log = std::make_shared<spdlog::logger>("log", std::move(sink));
    log->set_level(spdlog::level::info);
    log->flush_on(spdlog::level::info);
    spdlog::set_default_logger(std::move(log));
}

static void OnMessage(SKSE::MessagingInterface::Message* msg)
{
    switch (msg->type) {
    case SKSE::MessagingInterface::kPostLoad:
        if (!GetMenuFrameworkModule()) {
            logger::error("SKSE Menu Framework not loaded — calibration screen disabled");
            return;
        }
        Calibration::window = SKSEMenuFramework::AddWindow(Calibration::Render, true);
        if (!Calibration::window) {
            logger::error("SKSE Menu Framework AddWindow failed — calibration screen disabled");
            return;
        }
        SKSEMenuFramework::SetSection("First Launch Gamma");
        SKSEMenuFramework::AddSectionItem("Brightness", Calibration::RenderSection);
        SKSEMenuFramework::AddEvent(Calibration::OnFrameworkEvent, 0.0f);
        SKSEMenuFramework::AddInputEvent(Input::OnInput);
        break;
    case SKSE::MessagingInterface::kInputLoaded:
        Gamma::Init();
        if (auto ui = RE::UI::GetSingleton()) {
            ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuWatcher::Get());
        }
        break;
    default:
        break;
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    SetupLog();
    Config::Load();
    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
    logger::info("First Launch Gamma loaded");
    return true;
}
