// First Launch Gamma — modern-style brightness calibration screen for Skyrim SE/AE.
// Opens over the main menu on first launch, drives the game's own fGamma:Display setting,
// and saves it to SkyrimPrefs.ini. Re-openable from the SKSE Menu Framework menu.

#include "SKSEMenuFramework.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <string>

namespace logger = SKSE::log;
namespace IG = ImGuiMCP;

// ---------------------------------------------------------------------------
// Config  (Data/SKSE/Plugins/FirstLaunchGamma.ini)
// ---------------------------------------------------------------------------
namespace Config
{
    inline constexpr const char* kSection = "General";

    inline bool  completed = false;
    inline bool  invertDirection = false;  // flip if the preview and the game disagree on direction
    inline float minGamma = 0.6f;          // vanilla brightness slider range
    inline float maxGamma = 1.4f;
    inline float defaultGamma = 1.0f;

    inline std::string Path()
    {
        return (std::filesystem::current_path() / "Data" / "SKSE" / "Plugins" / "FirstLaunchGamma.ini").string();
    }

    inline float ReadFloat(const char* key, float def)
    {
        char buf[64]{};
        GetPrivateProfileStringA(kSection, key, std::format("{}", def).c_str(), buf, sizeof(buf), Path().c_str());
        try {
            return std::stof(buf);
        } catch (...) {
            return def;
        }
    }

    inline void Load()
    {
        const auto p = Path();
        completed = GetPrivateProfileIntA(kSection, "bCompleted", 0, p.c_str()) != 0;
        invertDirection = GetPrivateProfileIntA(kSection, "bInvertDirection", 0, p.c_str()) != 0;
        minGamma = ReadFloat("fMinGamma", 0.6f);
        maxGamma = ReadFloat("fMaxGamma", 1.4f);
        defaultGamma = ReadFloat("fDefaultGamma", 1.0f);
        if (minGamma >= maxGamma) {
            minGamma = 0.6f;
            maxGamma = 1.4f;
        }
        logger::info("Config: completed={} invert={} range=[{:.2f},{:.2f}] default={:.2f}",
            completed, invertDirection, minGamma, maxGamma, defaultGamma);
    }

    inline void MarkCompleted()
    {
        completed = true;
        WritePrivateProfileStringA(kSection, "bCompleted", "1", Path().c_str());
    }
}

// ---------------------------------------------------------------------------
// Game gamma setting (fGamma:Display in SkyrimPrefs.ini — same value the
// vanilla Brightness slider writes; changing data.f applies live)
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

    inline void Set(float g)
    {
        if (setting) {
            setting->data.f = std::clamp(g, Config::minGamma, Config::maxGamma);
        }
    }

    inline void Save()
    {
        if (auto ini = RE::INIPrefSettingCollection::GetSingleton()) {
            ini->WriteAllSettings();
            logger::info("Saved fGamma={:.3f} to SkyrimPrefs.ini", Get());
        }
    }
}

// ---------------------------------------------------------------------------
// Calibration screen
// ---------------------------------------------------------------------------
namespace Calibration
{
    inline MENU_WINDOW window = nullptr;
    inline float       pending = 1.0f;   // slider value while the screen is open
    inline float       original = 1.0f;  // value when the screen was opened (for Skip)

    // Encoded (pre-gamma) grey levels of the three emblems: clearly / barely / not visible.
    inline constexpr float kLevels[3] = { 0.10f, 0.05f, 0.025f };
    inline constexpr const char* kLabels[3] = { "Clearly visible", "Barely visible", "Not visible" };

    // Approximation of the game's gamma so the emblems react to the slider.
    // (ImGui draws after the game's post-process, so the real fGamma doesn't touch it.)
    inline float Preview(float v, float g)
    {
        return Config::invertDirection ? std::pow(v, g) : std::pow(v, 1.0f / g);
    }

    inline IG::ImU32 Grey(float v)
    {
        const auto c = static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        return IM_COL32(c, c, c, 255);
    }

    inline IG::ImVec2 V(float x, float y) { return IG::ImVec2{ x, y }; }

    // Simple original emblem: ring, inner diamond, four ticks.
    inline void DrawEmblem(IG::ImDrawList* dl, IG::ImVec2 c, float r, IG::ImU32 col)
    {
        using namespace IG::ImDrawListManager;
        AddCircle(dl, c, r, col, 64, r * 0.08f);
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
        IG::SetCursorPosX((IG::GetWindowWidth() - size.x) * 0.5f);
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
        pending = original;
        window->IsOpen = true;
        logger::info("Calibration opened (current fGamma={:.3f})", original);
    }

    inline void Close(bool confirm)
    {
        if (confirm) {
            Gamma::Set(pending);
        } else {
            Gamma::Set(original);
        }
        Gamma::Save();
        Config::MarkCompleted();
        window->IsOpen = false;
    }

    void __stdcall Render()
    {
        auto vp = IG::GetMainViewport();
        const float W = vp->Size.x, H = vp->Size.y;

        IG::SetNextWindowPos(vp->Pos, IG::ImGuiCond_Always);
        IG::SetNextWindowSize(vp->Size, IG::ImGuiCond_Always);
        IG::PushStyleColor(IG::ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowRounding, 0.0f);
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowBorderSize, 0.0f);

        IG::Begin("##FirstLaunchGamma", nullptr,
            IG::ImGuiWindowFlags_NoDecoration | IG::ImGuiWindowFlags_NoMove | IG::ImGuiWindowFlags_NoSavedSettings);

        const float ui = std::max(1.0f, H / 1080.0f);  // scale with resolution

        // Title + instructions
        IG::Dummy(V(0, H * 0.10f));
        IG::SetWindowFontScale(2.2f * ui);
        CenteredText("Adjust Brightness", IM_COL32(255, 255, 255, 255));
        IG::SetWindowFontScale(1.2f * ui);
        IG::Dummy(V(0, 12 * ui));
        CenteredText("Move the slider until the middle symbol is barely visible.");
        CenteredText("The right symbol should be invisible.", IM_COL32(150, 150, 150, 255));

        // Emblems
        IG::Dummy(V(0, H * 0.05f));
        const auto origin = IG::GetCursorScreenPos();
        const float tileH = H * 0.30f;
        IG::Dummy(V(W, tileH));
        auto dl = IG::GetWindowDrawList();
        const float r = tileH * 0.32f;
        for (int i = 0; i < 3; ++i) {
            const float cx = vp->Pos.x + W * (0.25f + 0.25f * i);
            const float cy = origin.y + tileH * 0.42f;
            DrawEmblem(dl, V(cx, cy), r, Grey(Preview(kLevels[i], pending)));
            const auto ts = IG::CalcTextSize(kLabels[i]);
            IG::ImDrawListManager::AddText(dl, V(cx - ts.x * 0.5f, cy + r + 18 * ui), IM_COL32(110, 110, 110, 255), kLabels[i]);
        }

        // Slider (live-applies to the game)
        IG::Dummy(V(0, H * 0.04f));
        const float sliderW = W * 0.40f;
        IG::SetCursorPosX((W - sliderW) * 0.5f);
        IG::PushItemWidth(sliderW);
        IG::PushStyleVar(IG::ImGuiStyleVar_GrabMinSize, 18.0f * ui);
        IG::PushStyleVar(IG::ImGuiStyleVar_FramePadding, V(8 * ui, 8 * ui));
        if (IG::SliderFloat("##gamma", &pending, Config::minGamma, Config::maxGamma, "%.2f")) {
            Gamma::Set(pending);
        }
        IG::PopStyleVar(2);
        IG::PopItemWidth();

        // Keyboard / gamepad nudging
        const float step = (Config::maxGamma - Config::minGamma) / 80.0f;
        if (IG::IsKeyPressed(IG::ImGuiKey_LeftArrow, true) || IG::IsKeyPressed(IG::ImGuiKey_GamepadDpadLeft, true)) {
            pending = std::clamp(pending - step, Config::minGamma, Config::maxGamma);
            Gamma::Set(pending);
        }
        if (IG::IsKeyPressed(IG::ImGuiKey_RightArrow, true) || IG::IsKeyPressed(IG::ImGuiKey_GamepadDpadRight, true)) {
            pending = std::clamp(pending + step, Config::minGamma, Config::maxGamma);
            Gamma::Set(pending);
        }

        // Buttons
        IG::Dummy(V(0, 24 * ui));
        const float bw = 150 * ui, bh = 40 * ui, gap = 16 * ui;
        IG::SetCursorPosX((W - (bw * 3 + gap * 2)) * 0.5f);
        bool done = false, confirm = false;
        if (IG::Button("Default", V(bw, bh))) {
            pending = std::clamp(Config::defaultGamma, Config::minGamma, Config::maxGamma);
            Gamma::Set(pending);
        }
        IG::SameLine(0, gap);
        if (IG::Button("Skip", V(bw, bh))) {
            done = true;
        }
        IG::SameLine(0, gap);
        if (IG::Button("Confirm", V(bw, bh)) || IG::IsKeyPressed(IG::ImGuiKey_Enter, false) ||
            IG::IsKeyPressed(IG::ImGuiKey_GamepadFaceDown, false)) {
            done = confirm = true;
        }

        IG::Dummy(V(0, 18 * ui));
        IG::SetWindowFontScale(1.0f * ui);
        CenteredText("Left/Right to adjust  -  Enter to confirm  -  Change later in Settings > Display > Brightness",
            IM_COL32(90, 90, 90, 255));

        IG::End();
        IG::PopStyleVar(2);
        IG::PopStyleColor();

        if (done) {
            Close(confirm);
        }
    }

    // Entry in the SKSE Menu Framework menu so it can be re-run.
    void __stdcall RenderSection()
    {
        IG::Text("Current brightness (fGamma): %.2f", Gamma::Get());
        if (IG::Button("Open calibration screen")) {
            SKSEMenuFramework::GetMainWindow()->IsOpen = false;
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
        if (e && e->opening && e->menuName == RE::MainMenu::MENU_NAME && !Config::completed && !shown) {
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
        if (!SKSEMenuFramework::IsInstalled()) {
            logger::error("SKSE Menu Framework not installed — calibration screen disabled");
            return;
        }
        Calibration::window = SKSEMenuFramework::AddWindow(Calibration::Render, true);
        SKSEMenuFramework::SetSection("First Launch Gamma");
        SKSEMenuFramework::AddSectionItem("Brightness", Calibration::RenderSection);
        break;
    case SKSE::MessagingInterface::kInputLoaded:
        // Prefs INI is loaded by now; main menu hasn't opened yet.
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
