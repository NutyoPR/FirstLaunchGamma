#pragma once
// Textures and fonts.
//
// Textures: ONE image file per asset. The plugin decodes it itself, shrinks it with an area filter to
// the exact pixel size it's drawn at, and creates the texture on the game's D3D11 device. So a single
// large PNG stays sharp at 1080p, 1440p and 4K, with no per-resolution copies. (ImGui's DX11 renderer
// doesn't use mipmaps, so drawing a big texture small without this would shimmer.)
#include "SKSEMenuFramework.h"

namespace Assets
{
    struct Texture
    {
        ImGuiMCP::ImTextureID id = nullptr;
        float                 w = 0.0f, h = 0.0f;  // pixel size of THIS texture
        explicit operator bool() const { return id != nullptr && w > 0.0f && h > 0.0f; }
    };

    // Native size of an image file (0x0 if it can't be read). path is relative to the game folder.
    std::pair<float, float> Size(const std::string& path);

    // Texture resampled to `drawHeight` px tall (width keeps the aspect). Never upscaled: if drawHeight
    // is larger than the image (or 0), the native image is returned and the GPU stretches it.
    // keepPixels: also keep the resampled pixels in RAM so GetDither can mask them without
    // decoding the file again (freed by ReleaseDither).
    const Texture& Get(const std::string& path, float drawHeight = 0.0f, bool keepPixels = false);

    // Dither layers for Get(path, drawHeight), split by a 4x4 Bayer pattern into two DISJOINT masks:
    // high=true keeps the k/16 of pixels (k 1..15) that are drawn one 8-bit step brighter, high=false
    // keeps the other (16-k)/16. Every pixel is drawn exactly once, so edges and fades blend correctly.
    // Made on demand, freed by ReleaseDither() when the screen closes.
    const Texture& GetDither(const std::string& path, float drawHeight, int k, bool high);
    void           ReleaseDither();
    // Call before any GetDither in a frame: frees the dither textures (the pixels stay) once more
    // than maxTextures exist, so sweeping the slider doesn't pile up VRAM. Safe: nothing drawn yet this frame.
    void           TrimDither(size_t maxTextures);

    // Fonts ship at fixed pixel sizes and are only ever scaled DOWN, so text stays sharp.
    void PushFontPx(float px);
    void PopFontPx();
}
