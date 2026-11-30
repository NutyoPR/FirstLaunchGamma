// First Launch Gamma — modern brightness calibration screen for Skyrim SE/AE.
// Opens over the main menu on first launch and drives the game's own fGamma setting.
//
// Modules:  Config  (INI loading, completion state)   Gamma  (fGamma read/write/curve)
//           Input   (keyboard/gamepad events)          Assets (textures, fonts)
//           Screen  (layout, drawing, state)

#include "Config.h"
#include "Gamma.h"
#include "Screen.h"
#include "SKSEMenuFramework.h"

namespace
{
    bool shown = false;

    bool ShouldShow() { return !shown && Config::Get().showOnFirstLaunch && !Config::IsCompleted(); }
    bool OpenAtStartup() { return _stricmp(Config::Get().openAt.c_str(), "MainMenu") != 0; }

    // Skyrim.ini [General] sIntroSequence: the Bethesda logo video, empty when disabled
    bool HasIntro()
    {
        if (auto ini = RE::INISettingCollection::GetSingleton()) {
            if (auto s = ini->GetSetting("sIntroSequence:General")) {
                const char* v = s->GetString();
                return v && *v;
            }
        }
        return true;  // unknown: assume there is one and wait for the main menu
    }

    void ShowNow(bool instantBlack)
    {
        shown = true;
        Screen::Open(true, instantBlack);
    }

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
            Screen::CheckExternalClose();
            // after the intro (or straight away without one) the main menu opens: cover it instantly
            if (e->opening && e->menuName == RE::MainMenu::MENU_NAME && ShouldShow()) {
                ShowNow(OpenAtStartup());
            }
            return RE::BSEventNotifyControl::kContinue;
        }

    };

    void SetupLog()
    {
        auto dir = logger::log_directory();
        if (!dir) {
            return;
        }
        std::shared_ptr<spdlog::sinks::basic_file_sink_mt> sink;
        try {
            sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*dir / "FirstLaunchGamma.log").string(), true);
        } catch (...) {
            return;  // e.g. Documents path not representable in the ANSI code page: run without a log
        }
        auto log = std::make_shared<spdlog::logger>("log", std::move(sink));
        log->set_level(spdlog::level::info);
        log->flush_on(spdlog::level::info);
        spdlog::set_default_logger(std::move(log));
    }

    void OnMessage(SKSE::MessagingInterface::Message* msg)
    {
        switch (msg->type) {
        case SKSE::MessagingInterface::kPostLoad:
            if (!GetMenuFrameworkModule()) {
                logger::error("SKSE Menu Framework not loaded: calibration screen disabled");
                return;
            }
            Screen::Register();
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            // no intro video: show before the main menu even starts loading in
            if (OpenAtStartup() && ShouldShow() && !HasIntro()) {
                logger::info("No intro video: opening at startup");
                ShowNow(true);
            }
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
