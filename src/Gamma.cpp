#include "Gamma.h"

namespace Gamma
{
    namespace
    {
        RE::Setting* setting = nullptr;
    }

    bool Init()
    {
        if (setting) {
            return true;
        }
        if (auto ini = RE::INIPrefSettingCollection::GetSingleton()) {
            setting = ini->GetSetting("fGamma:Display");
        }
        if (!setting) {
            logger::error("fGamma:Display not found");
        }
        return setting != nullptr;
    }

    bool  Available() { return setting != nullptr; }
    float Get() { return setting ? setting->GetFloat() : 1.0f; }
    void  Set(float g) { if (setting) setting->data.f = g; }

    void Save()
    {
        if (auto ini = RE::INIPrefSettingCollection::GetSingleton()) {
            ini->WriteAllSettings();
            logger::info("Wrote fGamma={:.3f} to SkyrimPrefs.ini (no effect if the file is read-only)", Get());
        }
    }
}
