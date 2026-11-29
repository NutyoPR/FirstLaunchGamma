#pragma once
// Textures (via SKSE Menu Framework) and fonts. Textures are loaded once and cached; their
// pixel size is read from the PNG header so layouts can keep the image's aspect ratio.
#include "SKSEMenuFramework.h"

namespace Assets
{
    struct Texture
    {
        ImGuiMCP::ImTextureID id = 0;
        float                 w = 0.0f, h = 0.0f;
        explicit operator bool() const { return id != 0 && w > 0.0f && h > 0.0f; }
    };

    // path relative to the game folder, e.g. "Data\\Interface\\ImGuiIcons\\Icons\\Enter.png"
    const Texture& Get(const std::string& path);

    // smallest candidate at least `drawSize` px wide (or tall, with byHeight), else the largest one
    const Texture& Pick(const std::vector<std::string>& candidates, float drawSize, bool byHeight = false);

    // Fonts ship at fixed pixel sizes and are only ever scaled DOWN, so text stays sharp.
    void PushFontPx(float px);
    void PopFontPx();
}
