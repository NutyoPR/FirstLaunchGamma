// First Launch Gamma — modern-style brightness calibration screen for Skyrim SE/AE.
// Opens over the main menu on first launch, drives the game's own fGamma:Display setting,
// and saves it to SkyrimPrefs.ini. Re-openable from the SKSE Menu Framework menu.
//
// Note: in Skyrim a HIGHER fGamma is BRIGHTER (0.6 = darkest, 1.4 = brightest), verified in game.
// The UI works in "brightness" (0..1, right = brighter) and maps that onto fGamma.

#include "SKSEMenuFramework.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <string>

namespace logger = SKSE::log;
namespace IG = ImGuiMCP;

// ---------------------------------------------------------------------------
// Config  (<game dir>/Data/SKSE/Plugins/FirstLaunchGamma.ini)
// ---------------------------------------------------------------------------
namespace Config
{
    inline constexpr const wchar_t* kSection = L"General";

    inline bool  completed = false;
    inline float minGamma = 0.6f;          // vanilla range: 0.6 (darkest) .. 1.4 (brightest)
    inline float maxGamma = 1.4f;
    inline float defaultGamma = 1.0f;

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
        defaultGamma = ReadFloat(L"fDefaultGamma", 1.0f);
        if (minGamma >= maxGamma) {
            minGamma = 0.6f;
            maxGamma = 1.4f;
        }
        defaultGamma = std::clamp(defaultGamma, minGamma, maxGamma);
        logger::info("Config: completed={} range=[{:.2f},{:.2f}] default={:.2f}",
            completed, minGamma, maxGamma, defaultGamma);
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
    inline void  SetRaw(float g) { if (setting) setting->data.f = g; }

    // brightness 0..1 (right = brighter) <-> fGamma
    inline float FromBrightness(float t)
    {
        return Config::minGamma + t * (Config::maxGamma - Config::minGamma);
    }
    inline float ToBrightness(float g)
    {
        return std::clamp((g - Config::minGamma) / (Config::maxGamma - Config::minGamma), 0.0f, 1.0f);
    }

    inline void Save()
    {
        if (auto ini = RE::INIPrefSettingCollection::GetSingleton()) {
            ini->WriteAllSettings();
            logger::info("Wrote fGamma={:.3f} to SkyrimPrefs.ini (fails silently if the file is read-only)", Get());
        }
    }
}

// ---------------------------------------------------------------------------
// Calibration screen
// ---------------------------------------------------------------------------
namespace Calibration
{
    inline MENU_WINDOW window = nullptr;
    inline bool        active = false;     // we opened it and haven't resolved it yet
    inline float       brightness = 0.5f;  // 0..1 slider value
    inline float       original = 1.0f;    // raw fGamma at open (restored on Skip, unclamped)
    inline int         framesOpen = 0;

    // Game output levels (pre-gamma, 0..1) of the three emblems: clearly / barely / not visible.
    // At fGamma 1.0 (vanilla default) they render as exactly 16 / 5 / 2 out of 255:
    //  - 5/255 (~2%) mirrors the PLUGE near-black step: on a correctly set up sRGB display at
    //    default gamma it is just visible, so a good display ends up at (or near) vanilla 1.0.
    //  - 2/255 brackets it from below: if this one shows, blacks are being lifted too far.
    //  - 16/255 is a reference that should be clearly visible at any sane setting.
    inline constexpr float       kLevels[3] = { 16.0f / 255.0f, 5.0f / 255.0f, 2.0f / 255.0f };
    inline constexpr const char* kLabels[3] = { "Clearly visible", "Barely visible", "Not visible" };

    // Same math as the game's ISHDR pass: saturate, then pow(x, 1/fGamma), written to an 8-bit UNORM
    // target. ImGui writes raw bytes to that same target (verified: 26/13/6 measured on screen for
    // 0.10/0.05/0.025 at fGamma 1.0), so the preview is the game's actual output, not an estimate.
    inline float Preview(float v, float t) { return std::pow(std::clamp(v, 0.0f, 1.0f), 1.0f / Gamma::FromBrightness(t)); }

    inline IG::ImU32 Grey(float v)
    {
        const auto c = static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        return IM_COL32(c, c, c, 255);
    }

    inline IG::ImVec2 V(float x, float y) { return IG::ImVec2{ x, y }; }

    inline void Apply() { Gamma::SetRaw(Gamma::FromBrightness(brightness)); }

    // Simple original emblem: ring, inner diamond, four ticks.
    inline void DrawEmblem(IG::ImDrawList* dl, IG::ImVec2 c, float r, IG::ImU32 col)
    {
        using namespace IG::ImDrawListManager;
        AddCircle(dl, c, r, col, 64, r * 0.12f);
        const float d = r * 0.55f;
        AddQuadFilled(dl, V(c.x, c.y - d), V(c.x + d * 0.6f, c.y), V(c.x, c.y + d), V(c.x - d * 0.6f, c.y), col);
        const float t0 = r * 0.72f, t1 = r * 0.9f, th = r * 0.06f;
        AddLine(dl, V(c.x, c.y - t0), V(c.x, c.y - t1), col, th);
        AddLine(dl, V(c.x, c.y + t0), V(c.x, c.y + t1), col, th);
        AddLine(dl, V(c.x - t0, c.y), V(c.x - t1, c.y), col, th);
        AddLine(dl, V(c.x + t0, c.y), V(c.x + t1, c.y), col, th);
    }

    inline void CenteredText(const char* text, IG::ImU32 col = IM_COL32(220, 220, 220, 255))
    {
        const auto size = IG::CalcTextSize(text);
        IG::SetCursorPosX(std::max(0.0f, (IG::GetWindowWidth() - size.x) * 0.5f));
        IG::PushStyleColor(IG::ImGuiCol_Text, col);
        IG::TextUnformatted(text);
        IG::PopStyleColor();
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
        brightness = Gamma::ToBrightness(original);
        framesOpen = 0;
        active = true;
        window->IsOpen = true;
        logger::info("Calibration opened (fGamma={:.3f})", original);
    }

    inline void Confirm()
    {
        Apply();
        Gamma::Save();
        Config::MarkCompleted();
        active = false;
        window->IsOpen = false;
        logger::info("Calibration confirmed: fGamma={:.3f}", Gamma::Get());
    }

    inline void Skip()
    {
        Gamma::SetRaw(original);  // exact original, no clamp, no INI rewrite
        Config::MarkCompleted();
        active = false;
        window->IsOpen = false;
        logger::info("Calibration skipped, fGamma restored to {:.3f}", original);
    }

    // If SMF closed the window on its own (e.g. Esc), treat it as Skip.
    inline void CheckExternalClose()
    {
        if (active && window && !window->IsOpen) {
            logger::info("Calibration window closed externally");
            Skip();
        }
    }

    void __stdcall Render()
    {
        auto vp = IG::GetMainViewport();
        const float W = vp->Size.x, H = vp->Size.y;
        const float ui = std::clamp(H / 1080.0f, 0.6f, 3.0f);

        IG::SetNextWindowPos(vp->Pos, IG::ImGuiCond_Always);
        IG::SetNextWindowSize(vp->Size, IG::ImGuiCond_Always);
        IG::PushStyleColor(IG::ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowRounding, 0.0f);
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowBorderSize, 0.0f);

        IG::Begin("##FirstLaunchGamma", nullptr,
            IG::ImGuiWindowFlags_NoDecoration | IG::ImGuiWindowFlags_NoMove | IG::ImGuiWindowFlags_NoSavedSettings);

        // Title + instructions
        IG::Dummy(V(0, H * 0.10f));
        IG::SetWindowFontScale(2.2f * ui);
        CenteredText("Adjust Brightness", IM_COL32(170, 170, 170, 255));
        IG::SetWindowFontScale(1.2f * ui);
        IG::Dummy(V(0, 12 * ui));
        CenteredText("Move the slider until the middle symbol is barely visible.", IM_COL32(140, 140, 140, 255));
        CenteredText("The right symbol should be invisible.", IM_COL32(100, 100, 100, 255));

        // Emblems
        IG::Dummy(V(0, H * 0.05f));
        const auto  origin = IG::GetCursorScreenPos();
        const float tileH = H * 0.30f;
        IG::Dummy(V(W, tileH));
        auto        dl = IG::GetWindowDrawList();
        const float r = tileH * 0.32f;
        for (int i = 0; i < 3; ++i) {
            const float cx = vp->Pos.x + W * (0.25f + 0.25f * i);
            const float cy = origin.y + tileH * 0.42f;
            DrawEmblem(dl, V(cx, cy), r, Grey(Preview(kLevels[i], brightness)));
            const auto ts = IG::CalcTextSize(kLabels[i]);
            IG::ImDrawListManager::AddText(dl, V(cx - ts.x * 0.5f, cy + r + 18 * ui), IM_COL32(80, 80, 80, 255), kLabels[i]);
        }

        // Slider: visible track + big white grab, shows brightness %
        IG::Dummy(V(0, H * 0.04f));
        const float sliderW = W * 0.40f;
        IG::SetCursorPosX((W - sliderW) * 0.5f);
        IG::PushItemWidth(sliderW);
        IG::PushStyleColor(IG::ImGuiCol_FrameBg, IM_COL32(28, 28, 28, 255));
        IG::PushStyleColor(IG::ImGuiCol_FrameBgHovered, IM_COL32(38, 38, 38, 255));
        IG::PushStyleColor(IG::ImGuiCol_FrameBgActive, IM_COL32(46, 46, 46, 255));
        IG::PushStyleColor(IG::ImGuiCol_SliderGrab, IM_COL32(150, 150, 150, 255));
        IG::PushStyleColor(IG::ImGuiCol_SliderGrabActive, IM_COL32(190, 190, 190, 255));
        IG::PushStyleVar(IG::ImGuiStyleVar_GrabMinSize, 22.0f * ui);
        IG::PushStyleVar(IG::ImGuiStyleVar_FramePadding, V(8 * ui, 8 * ui));
        IG::PushStyleVar(IG::ImGuiStyleVar_FrameRounding, 4.0f * ui);
        float pct = brightness * 100.0f;
        if (IG::SliderFloat("##brightness", &pct, 0.0f, 100.0f, "%.0f%%")) {
            brightness = std::clamp(pct / 100.0f, 0.0f, 1.0f);
            Apply();
        }
        const bool sliderFocused = IG::IsItemFocused();
        const bool sliderActive = IG::IsItemActive();
        IG::PopStyleVar(3);
        IG::PopStyleColor(5);
        IG::PopItemWidth();

        // Buttons
        IG::Dummy(V(0, 24 * ui));
        const float bw = 150 * ui, bh = 40 * ui, gap = 16 * ui;
        IG::SetCursorPosX((W - (bw * 3 + gap * 2)) * 0.5f);
        enum class Action { None, Confirm, Skip } action = Action::None;
        if (IG::Button("Default", V(bw, bh))) {
            brightness = Gamma::ToBrightness(Config::defaultGamma);
            Apply();
        }
        IG::SameLine(0, gap);
        if (IG::Button("Skip", V(bw, bh))) {
            action = Action::Skip;
        }
        IG::SameLine(0, gap);
        if (IG::Button("Confirm", V(bw, bh))) {
            action = Action::Confirm;
        }

        // Shortcuts — ignored for the first few frames so the key that opened the screen doesn't close it
        if (++framesOpen > 5 && action == Action::None) {
            const bool buttonFocused = IG::IsAnyItemFocused() && !sliderFocused;
            // Left/Right nudge only when nothing is focused/active (buttons use them for navigation,
            // an active slider handles them itself)
            if (!buttonFocused && !sliderFocused && !sliderActive) {
                const float step = 1.0f / 50.0f;
                if (IG::IsKeyPressed(IG::ImGuiKey_LeftArrow, true) || IG::IsKeyPressed(IG::ImGuiKey_GamepadDpadLeft, true)) {
                    brightness = std::clamp(brightness - step, 0.0f, 1.0f);
                    Apply();
                }
                if (IG::IsKeyPressed(IG::ImGuiKey_RightArrow, true) || IG::IsKeyPressed(IG::ImGuiKey_GamepadDpadRight, true)) {
                    brightness = std::clamp(brightness + step, 0.0f, 1.0f);
                    Apply();
                }
            }
            // Enter / A confirm only when nothing is focused (a focused button or slider handles it)
            if (!buttonFocused && !sliderFocused && !sliderActive &&
                (IG::IsKeyPressed(IG::ImGuiKey_Enter, false) || IG::IsKeyPressed(IG::ImGuiKey_KeypadEnter, false) ||
                    IG::IsKeyPressed(IG::ImGuiKey_GamepadFaceDown, false))) {
                action = Action::Confirm;
            }
            if (IG::IsKeyPressed(IG::ImGuiKey_Escape, false) || IG::IsKeyPressed(IG::ImGuiKey_GamepadFaceRight, false)) {
                action = Action::Skip;
            }
        }

        IG::Dummy(V(0, 18 * ui));
        IG::SetWindowFontScale(1.0f * ui);
        CenteredText("Left/Right to adjust  -  Enter to confirm  -  Esc to skip  -  Change later in Settings > Display > Brightness",
            IM_COL32(90, 90, 90, 255));

        IG::End();
        IG::PopStyleVar(2);
        IG::PopStyleColor();

        if (action == Action::Confirm) {
            Confirm();
        } else if (action == Action::Skip) {
            Skip();
        }
    }

    // Runs every SMF frame: catches the window being closed by SMF itself (hotkey / Esc).
    void __stdcall OnFrameworkEvent(SKSEMenuFramework::Model::EventType type)
    {
        if (type == SKSEMenuFramework::Model::kBeforeRender || type == SKSEMenuFramework::Model::kCloseMenu) {
            CheckExternalClose();
        }
    }

    // Entry in the SKSE Menu Framework menu so it can be re-run.
    void __stdcall RenderSection()
    {
        CheckExternalClose();
        IG::Text("Brightness: %.0f%%  (fGamma %.2f)", Gamma::ToBrightness(Gamma::Get()) * 100.0f, Gamma::Get());
        if (IG::Button("Open calibration screen")) {
            if (auto mainWin = SKSEMenuFramework::GetMainWindow()) {
                mainWin->IsOpen = false;
            }
            Open();
        }
    }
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
