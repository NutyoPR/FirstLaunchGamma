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
            if (e->opening && e->menuName == RE::MainMenu::MENU_NAME && !shown &&
                Config::Get().showOnFirstLaunch && !Config::IsCompleted()) {
                shown = true;
                Screen::Open(true);
            }
            return RE::BSEventNotifyControl::kContinue;
        }

    private:
        bool shown = false;
    };

    void SetupLog()
    {
        auto dir = logger::log_directory();
        if (!dir) {
            return;
        }
        auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>((*dir / "FirstLaunchGamma.log").string(), true);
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
