#include "Config.h"

namespace Config
{
    namespace
    {
        Settings          settings;
        std::atomic<bool> completed{ false };  // written on the render thread, read on the main thread

        using Ini = std::map<std::string, std::map<std::string, std::string>>;  // lower-case keys

        std::string Lower(std::string s)
        {
            std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }

        std::string PathStr(const std::filesystem::path& p)
        {
            const auto u8 = p.u8string();
            return { reinterpret_cast<const char*>(u8.data()), u8.size() };
        }

        std::string Trim(const std::string& s)
        {
            const auto b = s.find_first_not_of(" \t\r\n");
            const auto e = s.find_last_not_of(" \t\r\n");
            return b == std::string::npos ? std::string{} : s.substr(b, e - b + 1);
        }

        // Tiny UTF-8 INI reader (Win32 profile APIs mangle UTF-8, which breaks translated text).
        void ReadIni(const std::filesystem::path& path, Ini& ini)
        {
            std::ifstream f(path, std::ios::binary);
            if (!f) {
                return;
            }
            std::string line, section;
            bool        first = true;
            while (std::getline(f, line)) {
                if (first && line.starts_with("\xEF\xBB\xBF")) {
                    line.erase(0, 3);  // BOM
                }
                first = false;
                line = Trim(line);
                if (line.empty() || line[0] == ';' || line[0] == '#') {
                    continue;
                }
                if (line.front() == '[' && line.back() == ']') {
                    section = Lower(Trim(line.substr(1, line.size() - 2)));
                    continue;
                }
                const auto eq = line.find('=');
                if (eq == std::string::npos) {
                    continue;
                }
                auto value = Trim(line.substr(eq + 1));
                if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
                    value = value.substr(1, value.size() - 2);
                }
                ini[section][Lower(Trim(line.substr(0, eq)))] = value;
            }
            logger::info("Read {}", PathStr(path));
        }

        struct Reader
        {
            const Ini& ini;

            std::optional<std::string> Raw(const char* sec, const char* key) const
            {
                if (auto s = ini.find(Lower(sec)); s != ini.end()) {
                    if (auto k = s->second.find(Lower(key)); k != s->second.end()) {
                        return k->second;
                    }
                }
                return std::nullopt;
            }
            void Str(const char* sec, const char* key, std::string& out) const
            {
                if (auto v = Raw(sec, key)) out = *v;
            }
            void Float(const char* sec, const char* key, float& out) const
            {
                if (auto v = Raw(sec, key)) {
                    try { out = std::stof(*v); } catch (...) { logger::warn("[{}] {}: not a number: {}", sec, key, *v); }
                }
            }
            void Bool(const char* sec, const char* key, bool& out) const
            {
                if (auto v = Raw(sec, key)) {
                    const auto l = Lower(*v);
                    out = l == "1" || l == "true" || l == "yes" || l == "on";
                }
            }
            // "#RRGGBB", "#RRGGBBAA" or a single grey level "0..255"
            void Col(const char* sec, const char* key, Color& out) const
            {
                auto v = Raw(sec, key);
                if (!v || v->empty()) return;
                try {
                    if ((*v)[0] == '#' && (v->size() == 7 || v->size() == 9)) {
                        const auto n = std::stoul(v->substr(1), nullptr, 16);
                        if (v->size() == 7) out = { std::uint8_t(n >> 16), std::uint8_t(n >> 8), std::uint8_t(n), 255 };
                        else out = { std::uint8_t(n >> 24), std::uint8_t(n >> 16), std::uint8_t(n >> 8), std::uint8_t(n) };
                    } else {
                        const auto g = std::uint8_t(std::clamp(std::stoi(*v), 0, 255));
                        out = { g, g, g, 255 };
                    }
                } catch (...) {
                    logger::warn("[{}] {}: not a colour: {}", sec, key, *v);
                }
            }
            std::vector<std::string> List(const char* sec, const char* key) const
            {
                std::vector<std::string> out;
                if (auto v = Raw(sec, key)) {
                    std::stringstream ss(*v);
                    std::string       item;
                    while (std::getline(ss, item, ',')) {
                        if (auto t = Trim(item); !t.empty()) out.push_back(t);
                    }
                }
                return out;
            }
        };

        std::filesystem::path GameDir()
        {
            wchar_t exe[MAX_PATH * 4]{};
            GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
            return std::filesystem::path(exe).parent_path();
        }

        std::filesystem::path ConfigDir() { return GameDir() / "Data" / "SKSE" / "Plugins" / "FirstLaunchGamma"; }

        std::filesystem::path StatePath()
        {
            if (auto dir = logger::log_directory()) {  // My Games/<Skyrim>/SKSE
                return *dir / "FirstLaunchGamma_State.ini";
            }
            return ConfigDir() / "State.ini";
        }
    }

    const Settings& Get() { return settings; }

    void Load()
    {
        Ini ini, custom;
        ReadIni(ConfigDir() / "FirstLaunchGamma.ini", ini);
        ReadIni(ConfigDir() / "Custom.ini", custom);  // modpack overrides win
        // per-key merge: Custom.ini only overrides the keys it sets
        // (a logo with fewer sections ends the list with fSectionNEnd=-1)
        for (auto& [sec, keys] : custom) {
            for (auto& [k, v] : keys) ini[sec][k] = v;
        }
        const Reader r{ ini };
        auto&        s = settings;

        r.Bool("General", "bShowOnFirstLaunch", s.showOnFirstLaunch);
        r.Str("General", "sOpenAt", s.openAt);
        r.Bool("General", "bAlwaysShow", s.alwaysShow);
        {
            std::string v;
            r.Str("General", "fMinGamma", v);
            s.autoMinGamma = v.empty() || Lower(v) == "auto";
            if (!s.autoMinGamma) r.Float("General", "fMinGamma", s.minGamma);
        }
        r.Float("General", "fMaxGamma", s.maxGamma);
        r.Float("General", "fDefaultGamma", s.defaultGamma);
        r.Float("General", "fSnapToDefault", s.snap);
        r.Float("General", "fStep", s.step);
        r.Float("General", "fHoldDelay", s.holdDelay);
        r.Float("General", "fHoldSpeed", s.holdSpeed);
        r.Float("General", "fStickSpeed", s.stickSpeed);
        r.Float("General", "fFadeIn", s.fadeIn);
        r.Float("General", "fFadeOut", s.fadeOut);
        r.Bool("General", "bAllowBack", s.allowBack);
        r.Bool("General", "bBackMarksCompleted", s.backMarksCompleted);
        r.Bool("General", "bGammaAffectsUI", s.gammaAffectsUI);

        r.Bool("Sounds", "bEnabled", s.soundsEnabled);
        r.Str("Sounds", "sFocus", s.soundFocus);
        r.Str("Sounds", "sSlider", s.soundSlider);
        r.Str("Sounds", "sConfirm", s.soundConfirm);
        r.Str("Sounds", "sBack", s.soundBack);
        r.Float("Sounds", "fSliderInterval", s.sliderSoundInterval);

        r.Float("Screen", "fDesignWidth", s.designW);
        r.Float("Screen", "fDesignHeight", s.designH);
        r.Col("Screen", "cBackground", s.background);
        r.Str("Screen", "sFontPrefix", s.fontPrefix);
        if (auto sizes = r.List("Screen", "sFontSizes"); !sizes.empty()) {
            s.fontSizes.clear();
            for (auto& f : sizes) {
                try {
                    if (const float v = std::stof(f); v > 0.0f) s.fontSizes.push_back(v);
                } catch (...) {}
            }
            std::ranges::sort(s.fontSizes);
        }

        r.Bool("Logo", "bEnabled", s.logoEnabled);
        r.Str("Logo", "sTexture", s.logoTexture);
        r.Float("Logo", "fWidth", s.logoWidth);
        r.Float("Logo", "fCenterY", s.logoCenterY);
        r.Bool("Logo", "bDither", s.dither);
        s.sections.clear();
        for (int i = 1; i <= 16; ++i) {
            LogoSection sec;
            float       end = -1.0f;
            r.Float("Logo", std::format("fSection{}End", i).c_str(), end);
            if (end < 0.0f) break;
            sec.end = std::clamp(end, 0.0f, 1.0f);
            r.Float("Logo", std::format("fSection{}Start", i).c_str(), sec.start);
            r.Float("Logo", std::format("fSection{}Top", i).c_str(), sec.top);
            r.Float("Logo", std::format("fSection{}Bottom", i).c_str(), sec.bottom);
            r.Float("Logo", std::format("fSection{}Level", i).c_str(), sec.level);
            sec.top = std::clamp(sec.top, 0.0f, 1.0f);
            sec.bottom = std::clamp(sec.bottom, sec.top, 1.0f);
            s.sections.push_back(sec);
        }

        s.decor.clear();
        for (int i = 1; i <= 16; ++i) {
            const auto sec = std::format("Image{}", i);
            Decor      d;
            r.Str(sec.c_str(), "sTexture", d.texture);
            if (d.texture.empty()) continue;
            r.Float(sec.c_str(), "fX", d.x);
            r.Float(sec.c_str(), "fY", d.y);
            r.Float(sec.c_str(), "fWidth", d.width);
            r.Col(sec.c_str(), "cTint", d.tint);
            r.Bool(sec.c_str(), "bApplyGamma", d.applyGamma);
            s.decor.push_back(d);
        }

        r.Bool("Slider", "bEnabled", s.sliderEnabled);
        r.Float("Slider", "fCenterY", s.sliderY);
        r.Float("Slider", "fWidth", s.sliderWidth);
        r.Str("Slider", "sTrackTexture", s.trackTexture);
        r.Str("Slider", "sThumbTexture", s.thumbTexture);
        r.Float("Slider", "fTrackHeight", s.trackHeight);
        r.Float("Slider", "fTrackCap", s.trackCap);
        r.Col("Slider", "cTrackTint", s.trackTint);
        r.Col("Slider", "cThumbTint", s.thumbTint);
        r.Float("Slider", "fTrackThickness", s.trackThickness);
        r.Float("Slider", "fCapSize", s.capSize);
        r.Float("Slider", "fThumbWidth", s.thumbW);
        r.Float("Slider", "fThumbHeight", s.thumbH);
        r.Float("Slider", "fTickHeight", s.tickHeight);
        r.Col("Slider", "cTrack", s.trackColor);
        r.Col("Slider", "cCaps", s.capColor);
        r.Col("Slider", "cThumb", s.thumbColor);
        r.Col("Slider", "cThumbInner", s.thumbInner);
        r.Col("Slider", "cTick", s.tickColor);
        r.Bool("Slider", "bShowValue", s.showValue);
        r.Str("Slider", "sValueFormat", s.valueFormat);
        r.Float("Slider", "fValueSize", s.valueSize);
        r.Float("Slider", "fValueOffset", s.valueOffset);
        r.Col("Slider", "cValue", s.valueColor);

        r.Bool("Instruction", "bEnabled", s.instructionEnabled);
        r.Str("Instruction", "sText", s.instruction);
        r.Float("Instruction", "fCenterY", s.instructionY);
        r.Float("Instruction", "fSize", s.instructionSize);
        r.Col("Instruction", "cText", s.instructionColor);

        r.Bool("Hints", "bEnabled", s.hintsEnabled);
        r.Float("Hints", "fCenterY", s.hintsY);
        r.Float("Hints", "fSize", s.hintSize);
        r.Float("Hints", "fIconSize", s.iconSize);
        r.Float("Hints", "fGap", s.hintGap);
        r.Float("Hints", "fIconGap", s.hintIconGap);
        r.Col("Hints", "cText", s.hintColor);
        r.Col("Hints", "cHover", s.hoverColor);
        r.Col("Hints", "cIconTint", s.iconTint);
        r.Str("Hints", "sAdjust", s.labelAdjust);
        r.Str("Hints", "sConfirm", s.labelConfirm);
        r.Str("Hints", "sBack", s.labelBack);
        r.Str("Hints", "sIconPath", s.iconPath);
        r.Str("Hints", "sGamepadIcons", s.gamepadIcons);
        r.Str("Hints", "sKeyboardLeft", s.kbLeft);
        r.Str("Hints", "sKeyboardRight", s.kbRight);
        r.Str("Hints", "sKeyboardConfirm", s.kbConfirm);
        r.Str("Hints", "sKeyboardBack", s.kbBack);
        r.Str("Hints", "sXboxAdjust", s.xbAdjust);
        r.Str("Hints", "sXboxConfirm", s.xbConfirm);
        r.Str("Hints", "sXboxBack", s.xbBack);
        r.Str("Hints", "sPlayStationAdjust", s.psAdjust);
        r.Str("Hints", "sPlayStationConfirm", s.psConfirm);
        r.Str("Hints", "sPlayStationBack", s.psBack);

        if (s.sections.empty()) {
            s.sections = { { -1.0f, 0.337f, 0.0f, 1.0f, 2.0f }, { -1.0f, 0.7045f, 0.0f, 1.0f, 5.0f }, { -1.0f, 1.0f, 0.0f, 1.0f, 63.0f } };
        }

        // fMinGamma=Auto: the lowest useful value is where the math gives out, i.e. where the brightest
        // section that is meant to vanish (every level below the reference) rounds to black on an 8-bit
        // screen. Below that the whole test pattern is black, so the slider would do nothing.
        //   visible while 255 * (L/255)^(1/g) >= t   ->   g >= ln(L/255) / ln(t/255)
        //   t = 0.5 (round to nearest) or 1/32 with dithering (the first of 16 dither steps)
        if (s.autoMinGamma) {
            float ref = 0.0f, dark = 0.0f;
            for (auto& sec : s.sections) ref = std::max(ref, sec.level);
            for (auto& sec : s.sections) {
                if (sec.level > 0.0f && sec.level < ref) dark = std::max(dark, sec.level);
            }
            if (dark > 0.0f && dark < 255.0f) {
                const double t = s.dither ? 1.0 / 32.0 : 0.5;
                const double g = std::log(dark / 255.0) / std::log(t / 255.0);
                s.minGamma = static_cast<float>(std::floor(g * 100.0 + 1e-6) / 100.0);  // at the cap: just gone
                logger::info("fMinGamma=Auto -> {:.2f} (level {} disappears, dither {})", s.minGamma, dark, s.dither ? "on" : "off");
            } else {
                s.minGamma = 0.6f;
                logger::info("fMinGamma=Auto: no dark logo section, using 0.60");
            }
        }

        // sanity
        s.minGamma = std::max(0.05f, s.minGamma);
        s.maxGamma = std::max(0.05f, s.maxGamma);
        if (s.minGamma >= s.maxGamma) {
            logger::warn("fMinGamma ({:.2f}) >= fMaxGamma ({:.2f}), using 0.6..1.4", s.minGamma, s.maxGamma);
            s.minGamma = 0.6f;
            s.maxGamma = 1.4f;
        }
        s.defaultGamma = std::clamp(s.defaultGamma, s.minGamma, s.maxGamma);
        s.designW = std::max(1.0f, s.designW);
        s.designH = std::max(1.0f, s.designH);
        if (s.fontSizes.empty()) s.fontSizes = { 30, 40, 60, 80 };
        s.trackCap = std::clamp(s.trackCap, 0.0f, 0.49f);

        // completion state (outside Data)
        Ini state;
        ReadIni(StatePath(), state);
        bool done = false;
        Reader{ state }.Bool("State", "bCompleted", done);
        completed = done;

        logger::info("Config: open at {}, range [{:.2f},{:.2f}] default {:.2f}, logo {} ({} sections), completed={}",
            s.openAt, s.minGamma, s.maxGamma, s.defaultGamma, s.logoTexture, s.sections.size(), completed.load());
    }

    bool IsCompleted() { return completed && !settings.alwaysShow; }

    void MarkCompleted()
    {
        completed = true;
        const auto    path = StatePath();
        std::ofstream f(path, std::ios::trunc);
        f << "; First Launch Gamma: delete this file (or set bCompleted=0) to see the calibration screen again.\n"
             "[State]\nbCompleted=1\n";
        if (!f) {
            logger::error("Couldn't write {}", PathStr(path));
        }
    }
}
