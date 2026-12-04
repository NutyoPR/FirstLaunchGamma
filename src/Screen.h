#pragma once
// The calibration screen: layout, drawing and state. Everything visual comes from Config.
#include "SKSEMenuFramework.h"

namespace Screen
{
    void Register();                 // create the SMF window + menu entry (kPostLoad)
    // instantBlack: background is fully black from the first frame (only the content fades in),
    // so whatever is loading underneath is never seen
    bool Open(bool firstLaunch, bool instantBlack = false);  // false if it couldn't open yet
    bool AcceptsInput();             // open and not fading out
    void CheckExternalClose();

    // Sounds stay silent until the game has finished loading (main menu opened once):
    // Skyrim's audio isn't ready during the startup load and crashes if asked to play.
    void SetSoundsReady();

    void __stdcall Render();
    void __stdcall RenderSection();  // entry in the SKSE Menu Framework menu
    void __stdcall OnFrameworkEvent(SKSEMenuFramework::Model::EventType type);
}
