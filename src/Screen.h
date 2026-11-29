#pragma once
// The calibration screen: layout, drawing and state. Everything visual comes from Config.
#include "SKSEMenuFramework.h"

namespace Screen
{
    void Register();                 // create the SMF window + menu entry (kPostLoad)
    void Open(bool firstLaunch);
    bool AcceptsInput();             // open and not fading out
    void CheckExternalClose();

    void __stdcall Render();
    void __stdcall RenderSection();  // entry in the SKSE Menu Framework menu
    void __stdcall OnFrameworkEvent(SKSEMenuFramework::Model::EventType type);
}
