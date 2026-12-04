#pragma once
// All user/modpack-facing settings. Loaded from:
//   Data/SKSE/Plugins/FirstLaunchGamma/FirstLaunchGamma.ini   (documented defaults, shipped)
//   Data/SKSE/Plugins/FirstLaunchGamma/Custom.ini             (optional overrides for modpacks)
// Completion state lives OUTSIDE Data, in My Games/<Skyrim>/SKSE/FirstLaunchGamma_State.ini,
// so a modpack can never ship a "already calibrated" state by accident.

namespace Config
{
    struct Color
    {
        std::uint8_t r = 0, g = 0, b = 0, a = 255;
    };

    struct LogoSection
    {
        float start = -1.0f;  // left edge, 0..1 of the image width; -1 = where the previous section ended
        float end = 1.0f;     // right edge, 0..1 of the image width
        float top = 0.0f;     // top / bottom edge, 0..1 of the image height (for logos with several lines)
        float bottom = 1.0f;
        float level = 0.0f;   // game output level (0..255) at fGamma 1.0; goes through the gamma curve
    };

    // [Image1]..[Image16]: extra artwork (ornaments, dividers, frames) placed anywhere on the screen
    struct Decor
    {
        std::string texture;
        float       x = 0.0f, y = 720.0f;  // centre, design units (x from the middle)
        float       width = 400.0f;        // height follows the image's aspect ratio
        Color       tint{ 255, 255, 255, 255 };
        bool        applyGamma = false;    // true: brightens / darkens with the slider like the logo
    };

    struct Settings
    {
        // [General]
        bool  showOnFirstLaunch = true;
        std::string openAt = "Startup";    // Startup | MainMenu
        bool  alwaysShow = false;          // debug: show every launch
        float minGamma = 0.6f, maxGamma = 1.4f, defaultGamma = 1.0f;
        bool  autoMinGamma = true;         // fMinGamma=Auto: where the logo's dark sections have all gone black
        float snap = 0.015f;               // slider snaps to default when this close
        float step = 0.01f;                // one key / d-pad press
        float holdDelay = 0.35f, holdSpeed = 0.5f, stickSpeed = 0.6f;  // speeds in "slider ranges per second"
        float fadeIn = 0.35f, fadeOut = 0.6f;
        bool  allowBack = true;
        bool  backMarksCompleted = true;   // Esc/B on first launch: don't ask again
        bool  gammaAffectsUI = false;      // run UI colours through the gamma curve too

        // [Sounds] game sound descriptors (editor IDs), so UI sound replacers apply here too. Empty = silent.
        bool        soundsEnabled = true;
        std::string soundFocus = "UIMenuFocus", soundSlider = "UIMenuPrevNext", soundConfirm = "UIMenuOK", soundBack = "UIMenuCancel";
        float       sliderSoundInterval = 0.04f;  // min seconds between slider ticks while dragging / holding

        // [Screen]
        float       designW = 2560.0f, designH = 1440.0f;  // layout units; scaled to fit, centred
        Color       background{ 0, 0, 0, 255 };
        std::string fontPrefix = "FirstLaunchGamma-";
        std::vector<float> fontSizes{ 30, 40, 60, 80 };

        // [Logo]
        bool                     logoEnabled = true;
        std::string              logoTexture = "Data\\Interface\\FirstLaunchGamma\\Skyrim.png";  // one image, resampled to fit
        float                    logoWidth = 1600.0f, logoCenterY = 505.0f;
        std::vector<LogoSection> sections;
        bool                     dither = true;  // ordered dither between 8-bit steps: no jumps at near-black

        std::vector<Decor> decor;

        // [Slider]
        bool        sliderEnabled = true;
        float       sliderY = 902.0f, sliderWidth = 1040.0f;
        // textures (Skyrim's own slider art); the track is drawn 3-sliced: caps keep their shape, middle stretches
        std::string trackTexture = "Data\\Interface\\FirstLaunchGamma\\SliderTrack.png";
        std::string thumbTexture = "Data\\Interface\\FirstLaunchGamma\\SliderThumb.png";
        float       trackHeight = 28.0f, trackCap = 0.0667f;  // cap width as a fraction of the track image width
        Color       trackTint{ 255, 255, 255, 255 }, thumbTint{ 255, 255, 255, 255 };
        // fallback drawing when a texture is missing
        float       trackThickness = 4.0f, capSize = 18.0f, thumbW = 52.0f, thumbH = 60.0f, tickHeight = 14.0f;
        Color       trackColor{ 94, 94, 94, 255 }, capColor{ 138, 138, 138, 255 };
        Color       thumbColor{ 230, 230, 230, 255 }, thumbInner{ 106, 106, 106, 255 }, tickColor{ 94, 94, 94, 255 };
        bool        showValue = true;
        std::string valueFormat = "{:.2f}";
        float       valueSize = 36.0f, valueOffset = 64.0f;
        Color       valueColor{ 154, 154, 154, 255 };

        // [Instruction]
        bool        instructionEnabled = true;
        std::string instruction = "Adjust until the middle letters are barely visible and the first letters disappear.";
        float       instructionY = 1062.0f, instructionSize = 44.0f;
        Color       instructionColor{ 180, 180, 180, 255 };

        // [Hints]
        bool        hintsEnabled = true;
        float       hintsY = 1300.0f, hintSize = 38.0f, iconSize = 48.0f, hintGap = 68.0f, hintIconGap = 14.0f;
        Color       hintColor{ 154, 154, 154, 255 }, hoverColor{ 220, 220, 220, 255 }, iconTint{ 200, 200, 200, 255 };
        std::string labelAdjust = "Adjust", labelConfirm = "Confirm", labelBack = "Back";
        std::string iconPath = "Data\\Interface\\ImGuiIcons\\Icons\\";
        std::string gamepadIcons = "Xbox";  // Xbox | PlayStation
        std::string kbLeft = "Left.png", kbRight = "Right.png", kbConfirm = "Enter.png", kbBack = "Esc.png";
        std::string xbAdjust = "360_LS.png", xbConfirm = "360_A.png", xbBack = "360_B.png";
        std::string psAdjust = "PS3_LS.png", psConfirm = "PS3_A.png", psBack = "PS3_B.png";
    };

    const Settings& Get();

    void Load();

    bool IsCompleted();
    void MarkCompleted();
}
