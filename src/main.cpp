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
    bool              shown = false;
    bool              menuSinkAdded = false;
    std::atomic<bool> openOnFirstFrame{ false };  // no intro: show on the very first rendered frame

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
        if (Screen::Open(true, instantBlack)) {
            shown = true;  // if it couldn't open yet (settings not loaded), the next trigger retries
            openOnFirstFrame = false;
        }
    }

    // SKSE Menu Framework draws from the game's very first frame, loading screens included
    void __stdcall OnFrameworkEvent(SKSEMenuFramework::Model::EventType type)
    {
        if (type == SKSEMenuFramework::Model::kBeforeRender && openOnFirstFrame && ShouldShow()) {
            logger::info("Opening on the first frame (no intro video)");
            ShowNow(true);
        }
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
            if (e->opening && e->menuName == RE::MainMenu::MENU_NAME) {
                Screen::SetSoundsReady();  // startup load is done, audio is safe from here on
            }
            if (!e->opening || !ShouldShow()) {
                return RE::BSEventNotifyControl::kContinue;
            }
            if (OpenAtStartup()) {
                // after the intro, the first loading screen / main menu: cover it instantly, load underneath
                if (e->menuName == RE::LoadingMenu::MENU_NAME || e->menuName == RE::MistMenu::MENU_NAME ||
                    e->menuName == RE::MainMenu::MENU_NAME) {
                    logger::info("Opening over {}", e->menuName.c_str());
                    ShowNow(true);
                }
            } else if (e->menuName == RE::MainMenu::MENU_NAME) {
                ShowNow(false);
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
            SKSEMenuFramework::AddEvent(OnFrameworkEvent, 1.0f);
            if (OpenAtStartup() && ShouldShow()) {
                openOnFirstFrame = !HasIntro();
                logger::info("Startup mode: {}", openOnFirstFrame ? "no intro, first frame" : "intro, after it");
            }
            if (auto ui = RE::UI::GetSingleton()) {  // as early as possible, to catch the first loading screen
                ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuWatcher::Get());
                menuSinkAdded = true;
            }
            break;
        case SKSE::MessagingInterface::kInputLoaded:
            Gamma::Init();
            if (!menuSinkAdded) {
                if (auto ui = RE::UI::GetSingleton()) {
                    ui->AddEventSink<RE::MenuOpenCloseEvent>(MenuWatcher::Get());
                    menuSinkAdded = true;
                }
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
