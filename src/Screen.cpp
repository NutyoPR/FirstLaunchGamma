#include "Screen.h"
#include "Assets.h"
#include "Config.h"
#include "Gamma.h"
#include "Input.h"

namespace IG = ImGuiMCP;
namespace DL = ImGuiMCP::ImDrawListManager;

namespace Screen
{
    namespace
    {
        MENU_WINDOW       window = nullptr;
        std::atomic<bool> active{ false };   // opened by us, not resolved yet
        std::atomic<bool> closing{ false };  // fading out
        bool              firstLaunch = false;
        bool              instantBlack = false;
        float             gamma = 1.0f;      // slider value (actual fGamma)
        float             original = 1.0f;   // fGamma when opened (restored on Back / external close)
        float             time = 0.0f, fadeOut = 0.0f, holdTime = 0.0f;
        float             alphaNow = 0.0f, fadeFrom = 1.0f;  // fade-out starts from wherever the fade-in was
        int               soundTick = 0;           // slider value (in steps) last time a tick sound played
        float             soundTimer = 0.0f;
        std::string       lastHover;               // hovered footer button, for the focus sound
        int               frames = 0;

        // ---- layout: design units -> screen pixels, scaled to fit and centred ----
        struct Layout
        {
            float u, cx, oy, W, H, X, Y;
            IG::ImVec2 P(float x, float y) const { return { cx + x * u, oy + y * u }; }  // x from centre, y from top
        };

        Layout MakeLayout()
        {
            const auto& c = Config::Get();
            auto        vp = IG::GetMainViewport();
            Layout      l{};
            l.W = vp->Size.x;
            l.H = vp->Size.y;
            l.X = vp->Pos.x;
            l.Y = vp->Pos.y;
            l.u = std::min(l.H / c.designH, l.W / c.designW);
            l.cx = l.X + l.W * 0.5f;
            l.oy = l.Y + (l.H - c.designH * l.u) * 0.5f;
            return l;
        }

        IG::ImVec2 V(float x, float y) { return { x, y }; }
        float      Smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

        IG::ImU32 Rgba(float r, float g, float b, float a)
        {
            auto q = [](float v) { return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            return IM_COL32(q(r), q(g), q(b), q(a));
        }

        // a test-pattern level (0..255 at fGamma 1.0) through the game's gamma
        IG::ImU32 Level(float level, float alpha)
        {
            const float v = Gamma::Apply(level / 255.0f, gamma);
            return Rgba(v, v, v, alpha);
        }

        // a UI colour (static unless bGammaAffectsUI)
        IG::ImU32 Ui(const Config::Color& c, float alpha)
        {
            float r = c.r / 255.0f, g = c.g / 255.0f, b = c.b / 255.0f;
            if (Config::Get().gammaAffectsUI) {
                r = Gamma::Apply(r, gamma);
                g = Gamma::Apply(g, gamma);
                b = Gamma::Apply(b, gamma);
            }
            return Rgba(r, g, b, alpha * c.a / 255.0f);
        }

        // snap: only for mouse drags. Keys / d-pad / stick move in small steps and must pass through freely.
        void SetGamma(float g, bool snap = false)
        {
            const auto& c = Config::Get();
            g = std::clamp(g, c.minGamma, c.maxGamma);
            if (snap && std::abs(g - c.defaultGamma) < c.snap) {
                g = c.defaultGamma;
            }
            gamma = g;
            Gamma::Set(gamma);
        }

        std::atomic<bool> soundsReady{ false };

        // Skyrim's own UI sounds, by sound descriptor editor ID (same ones vanilla menus use).
        // Always played on the game's main thread (we render on the render thread), and only once
        // the game has finished loading: playing during the startup load crashes Skyrim's audio.
        void Sound(const std::string& editorID)
        {
            if (!soundsReady || !Config::Get().soundsEnabled || editorID.empty()) {
                return;
            }
            if (auto tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([id = editorID]() { RE::PlaySound(id.c_str()); });
            }
        }

        int Tick(float g) { return static_cast<int>(std::lround(g / std::max(0.001f, Config::Get().step))); }

        void TextAt(IG::ImVec2 center, const std::string& text, IG::ImU32 col)
        {
            const auto ts = IG::CalcTextSize(text.c_str());
            IG::SetCursorScreenPos(V(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f));
            IG::PushStyleColor(IG::ImGuiCol_Text, col);  // colour already carries the fade alpha
            IG::TextUnformatted(text.c_str());
            IG::PopStyleColor();
        }

        void Close(bool confirm)
        {
            Sound(confirm ? Config::Get().soundConfirm : Config::Get().soundBack);
            if (confirm) {
                SetGamma(gamma);
                if (auto tasks = SKSE::GetTaskInterface()) {  // write SkyrimPrefs.ini on the main thread
                    tasks->AddTask([]() { Gamma::Save(); });
                } else {
                    Gamma::Save();
                }
                Config::MarkCompleted();
                logger::info("Confirmed: fGamma={:.3f}", gamma);
            } else {
                Gamma::Set(original);  // exact old value, unclamped, nothing written
                if (firstLaunch && Config::Get().backMarksCompleted) {
                    Config::MarkCompleted();
                }
                logger::info("Back: fGamma restored to {:.3f}", original);
            }
            Input::Reset();
            closing = true;
            fadeOut = 0.0f;
            fadeFrom = alphaNow;
        }

        // ---------------------------------------------------------------- elements
        void DrawLogo(IG::ImDrawList* dl, const Layout& l, float alpha)
        {
            const auto& c = Config::Get();
            if (!c.logoEnabled) return;
            const auto [nw, nh] = Assets::Size(c.logoTexture);
            if (nw <= 0.0f) return;
            const float drawH = c.logoWidth * l.u * nh / nw;
            const auto& tex = Assets::Get(c.logoTexture, drawH, c.dither);
            if (!tex) return;
            float w = c.logoWidth * l.u, h = w * tex.h / tex.w;
            if (std::abs(tex.h - h) < 1.5f) {  // resampled to this size: draw texel-for-pixel (sharp, exact dither)
                w = tex.w;
                h = tex.h;
            }
            if (c.dither) Assets::TrimDither(16);  // a few sections x their current k; rebuilt as needed
            const auto  p = l.P(0, c.logoCenterY);
            const float x0 = std::round(p.x - w * 0.5f), y0 = std::round(p.y - h * 0.5f);  // pixel-aligned = sharp
            float       prev = 0.0f;
            for (auto& s : c.sections) {  // each section is a rectangle of the image at its own level
                const float a = s.start >= 0.0f ? s.start : prev;
                prev = s.end;
                if (s.end <= a || s.bottom <= s.top) continue;
                const auto pa = V(x0 + w * a, y0 + h * s.top), pb = V(x0 + w * s.end, y0 + h * s.bottom);
                const auto ua = V(a, s.top), ub = V(s.end, s.bottom);
                if (!c.dither) {
                    DL::AddImage(dl, tex.id, pa, pb, ua, ub, Level(s.level, alpha));
                    continue;
                }
                // The screen only has whole 8-bit steps, so near black a level jumps 0 -> 1 -> 2 as you
                // move the slider (e.g. YR vanishing at 0.77 all at once). Instead: (16-k)/16 of the pixels
                // at the step below and the other k/16 one step above (4x4 ordered dither) = the exact level.
                // The two masks don't overlap, so anti-aliased edges and fades blend like a single draw.
                // Above ~32/255 a single step is invisible, so bright sections are drawn plainly.
                const float v = std::clamp(Gamma::Apply(s.level / 255.0f, gamma), 0.0f, 1.0f) * 255.0f;
                float       lo = std::floor(v);
                int         k = static_cast<int>(std::lround((v - lo) * 16.0f));
                if (k >= 16) {
                    lo += 1.0f;
                    k = 0;
                }
                const Assets::Texture dLo = k > 0 && lo < 32.0f ? Assets::GetDither(c.logoTexture, drawH, k, false) : Assets::Texture{};
                const Assets::Texture dHi = k > 0 && lo < 32.0f ? Assets::GetDither(c.logoTexture, drawH, k, true) : Assets::Texture{};
                if (!dLo || !dHi) {  // no dither needed (or textures not ready yet): plain rounded level
                    DL::AddImage(dl, tex.id, pa, pb, ua, ub, Level(s.level, alpha));
                    continue;
                }
                const float l0 = lo / 255.0f, l1 = (lo + 1.0f) / 255.0f;
                DL::AddImage(dl, dLo.id, pa, pb, ua, ub, Rgba(l0, l0, l0, alpha));
                DL::AddImage(dl, dHi.id, pa, pb, ua, ub, Rgba(l1, l1, l1, alpha));
            }
        }

        void DrawDecor(IG::ImDrawList* dl, const Layout& l, float alpha)
        {
            for (auto& d : Config::Get().decor) {
                const auto [nw, nh] = Assets::Size(d.texture);
                if (nw <= 0.0f) continue;
                const float w = std::round(d.width * l.u), h = std::round(w * nh / nw);
                const auto& tex = Assets::Get(d.texture, h);
                if (!tex) continue;
                const auto  p = l.P(d.x, d.y);
                const float x0 = std::round(p.x - w * 0.5f), y0 = std::round(p.y - h * 0.5f);
                auto        col = Ui(d.tint, alpha);
                if (d.applyGamma) {
                    auto g = [](float v) { return Gamma::Apply(v, gamma); };
                    col = Rgba(g(d.tint.r / 255.0f), g(d.tint.g / 255.0f), g(d.tint.b / 255.0f), alpha * d.tint.a / 255.0f);
                }
                DL::AddImage(dl, tex.id, V(x0, y0), V(x0 + w, y0 + h), V(0, 0), V(1, 1), col);
            }
        }

        void DrawSlider(IG::ImDrawList* dl, const Layout& l, float alpha)
        {
            const auto& c = Config::Get();
            if (!c.sliderEnabled) return;
            const float u = l.u, sw = c.sliderWidth * u, cap = c.capSize * u;
            const auto  mid = l.P(0, c.sliderY);
            const float ty = mid.y;
            float       x0 = mid.x - sw * 0.5f + cap, x1 = mid.x + sw * 0.5f - cap;  // thumb travel
            const auto  bg = Ui(c.background, alpha);

            // track: Skyrim texture, 3-sliced (caps keep their aspect, middle stretches); else drawn
            const float trackH = std::round(c.trackHeight * u);
            const auto& track = Assets::Get(c.trackTexture, trackH);
            float       trackTop = ty - c.trackThickness * u;
            if (track) {
                const float L = std::round(mid.x - sw * 0.5f), R = std::round(mid.x + sw * 0.5f);
                const float y0 = std::round(ty - trackH * 0.5f), y1 = y0 + trackH;
                const float capW = std::round(std::min(c.trackCap * track.w * (trackH / track.h), sw * 0.5f)), k = c.trackCap;
                const auto  tint = Ui(c.trackTint, alpha);
                DL::AddImage(dl, track.id, V(L, y0), V(L + capW, y1), V(0, 0), V(k, 1), tint);
                DL::AddImage(dl, track.id, V(L + capW, y0), V(R - capW, y1), V(k, 0), V(1 - k, 1), tint);
                DL::AddImage(dl, track.id, V(R - capW, y0), V(R, y1), V(1 - k, 0), V(1, 1), tint);
                trackTop = y0;
                x0 = L + capW;  // thumb travels between the caps
                x1 = R - capW;
            } else {
                DL::AddLine(dl, V(x0, ty), V(x1, ty), Ui(c.trackColor, alpha), c.trackThickness * u);
                for (float ex : { x0 - cap * 0.5f, x1 + cap * 0.5f }) {  // diamond end caps
                    const float r = cap * 0.5f, ri = r * 0.55f;
                    DL::AddQuadFilled(dl, V(ex, ty - r), V(ex + r, ty), V(ex, ty + r), V(ex - r, ty), Ui(c.capColor, alpha));
                    DL::AddQuadFilled(dl, V(ex, ty - ri), V(ex + ri, ty), V(ex, ty + ri), V(ex - ri, ty), bg);
                }
            }

            x1 = std::max(x0 + 1.0f, x1);  // degenerate INI sizes: never divide by zero
            const float range = c.maxGamma - c.minGamma;
            const float tDef = (c.defaultGamma - c.minGamma) / range, t = (gamma - c.minGamma) / range;
            if (std::abs(gamma - c.defaultGamma) > 0.0005f) {  // default tick, above the line, hidden under the thumb
                const float dx = x0 + tDef * (x1 - x0);
                DL::AddLine(dl, V(dx, trackTop - c.tickHeight * u), V(dx, trackTop - 2.0f * u), Ui(c.tickColor, alpha), 2.0f * u);
            }

            // mouse: drag anywhere on the slider (snaps to default near the tick)
            const float grab = c.thumbW * u * 0.5f;
            IG::SetCursorScreenPos(V(x0 - grab, ty - c.thumbH * u * 0.6f));
            IG::InvisibleButton("##flg_slider", V(x1 - x0 + grab * 2, c.thumbH * u * 1.2f));
            if (IG::IsItemActive() && !closing) {
                SetGamma(c.minGamma + std::clamp((IG::GetMousePos().x - x0) / (x1 - x0), 0.0f, 1.0f) * range, true);
                Input::usingGamepad = false;
            }

            // thumb: Skyrim texture centred on the track; else a drawn triangle with a pentagon inset
            const float mx = x0 + t * (x1 - x0), tw = c.thumbW * u, th = c.thumbH * u;
            if (const auto& thumb = Assets::Get(c.thumbTexture, std::round(th))) {
                const float w = std::round(th) * thumb.w / thumb.h, x = std::round(mx - w * 0.5f), y = std::round(ty - th * 0.5f);
                DL::AddImage(dl, thumb.id, V(x, y), V(x + w, y + std::round(th)), V(0, 0), V(1, 1), Ui(c.thumbTint, alpha));
            } else {
                const float bx = mx - tw * 0.5f, by = ty - th * 0.57f;
                auto        Q = [&](float nx, float ny) { return V(bx + nx * tw, by + ny * th); };
                DL::AddTriangleFilled(dl, Q(0.5f, 0.03f), Q(0.96f, 0.97f), Q(0.04f, 0.97f), Ui(c.thumbColor, alpha));
                const IG::ImVec2 pent[5] = { Q(0.5f, 0.30f), Q(0.69f, 0.57f), Q(0.62f, 0.83f), Q(0.38f, 0.83f), Q(0.31f, 0.57f) };
                DL::AddConvexPolyFilled(dl, pent, 5, Ui(c.thumbInner, alpha));
            }

            if (c.showValue) {
                std::string value;
                try { value = std::vformat(c.valueFormat, std::make_format_args(gamma)); } catch (...) { value = std::format("{:.2f}", gamma); }
                Assets::PushFontPx(c.valueSize * u);
                TextAt(V(mx, ty + c.valueOffset * u), value, Ui(c.valueColor, alpha));
                Assets::PopFontPx();
            }
        }

        void DrawInstruction(const Layout& l, float alpha)
        {
            const auto& c = Config::Get();
            if (!c.instructionEnabled || c.instruction.empty()) return;
            Assets::PushFontPx(c.instructionSize * l.u);
            TextAt(l.P(0, c.instructionY), c.instruction, Ui(c.instructionColor, alpha));
            Assets::PopFontPx();
        }

        // One footer entry: icons + label. Returns true if clicked (when clickable).
        struct Hint
        {
            std::vector<std::string> icons;
            std::vector<std::string> fallback;  // text key caps if an icon is missing
            std::string              label;
            const char*              id = nullptr;  // null = not clickable
        };

        void DrawHints(IG::ImDrawList* dl, const Layout& l, float alpha, bool& clickedConfirm, bool& clickedBack, std::string& hoveredId)
        {
            const auto& c = Config::Get();
            if (!c.hintsEnabled) return;
            const float u = l.u, ih = c.iconSize * u, gapIcon = c.hintIconGap * u, gap = c.hintGap * u;
            const bool  pad = Input::usingGamepad.load();
            const bool  ps = _stricmp(c.gamepadIcons.c_str(), "PlayStation") == 0;
            auto        icon = [&](const std::string& f) { return c.iconPath + f; };

            std::vector<Hint> hints;
            if (pad) hints.push_back({ { icon(ps ? c.psAdjust : c.xbAdjust) }, { ps ? "L" : "LS" }, c.labelAdjust });
            else     hints.push_back({ { icon(c.kbLeft), icon(c.kbRight) }, { "<", ">" }, c.labelAdjust });
            hints.push_back({ { icon(pad ? (ps ? c.psConfirm : c.xbConfirm) : c.kbConfirm) }, { pad ? (ps ? "X" : "A") : "Enter" }, c.labelConfirm, "##flg_confirm" });
            if (c.allowBack) {
                hints.push_back({ { icon(pad ? (ps ? c.psBack : c.xbBack) : c.kbBack) }, { pad ? (ps ? "O" : "B") : "Esc" }, c.labelBack, "##flg_back" });
            }

            Assets::PushFontPx(c.hintSize * u);
            // measure
            auto iconW = [&](const Hint& h, size_t i) {
                const auto& t = Assets::Get(h.icons[i], std::round(ih));
                return t ? ih * t.w / t.h : std::max(ih, IG::CalcTextSize(h.fallback[i].c_str()).x + ih * 0.5f);
            };
            float total = 0.0f;
            for (auto& h : hints) {
                for (size_t i = 0; i < h.icons.size(); ++i) total += iconW(h, i) + gapIcon * 0.5f;
                total += gapIcon * 0.5f + IG::CalcTextSize(h.label.c_str()).x + gap;
            }
            total -= gap;

            const auto row = l.P(0, c.hintsY);
            float      x = row.x - total * 0.5f;
            for (auto& h : hints) {
                const float start = x;
                for (size_t i = 0; i < h.icons.size(); ++i) {
                    const float w = iconW(h, i);
                    if (const auto& t = Assets::Get(h.icons[i], std::round(ih))) {
                        const float ix = std::round(x), iy = std::round(row.y - ih * 0.5f);
                        DL::AddImage(dl, t.id, V(ix, iy), V(ix + w, iy + std::round(ih)), V(0, 0), V(1, 1), Ui(c.iconTint, alpha));
                    } else {
                        DL::AddRect(dl, V(x, row.y - ih * 0.45f), V(x + w, row.y + ih * 0.45f), Ui(c.hintColor, alpha), ih * 0.12f, 0, 2.0f * u);
                        TextAt(V(x + w * 0.5f, row.y), h.fallback[i], Ui(c.hintColor, alpha));
                    }
                    x += w + gapIcon * 0.5f;
                }
                x += gapIcon * 0.5f;
                const float lw = IG::CalcTextSize(h.label.c_str()).x;
                bool        hovered = false;
                if (h.id) {
                    IG::SetCursorScreenPos(V(start - 6 * u, row.y - ih * 0.6f));
                    const bool pressed = IG::InvisibleButton(h.id, V(x + lw - start + 12 * u, ih * 1.2f));
                    hovered = IG::IsItemHovered() && !closing;
                    if (hovered) hoveredId = h.id;
                    if (pressed && !closing) {
                        (std::string_view(h.id) == "##flg_confirm" ? clickedConfirm : clickedBack) = true;
                    }
                }
                TextAt(V(x + lw * 0.5f, row.y), h.label, Ui(hovered ? c.hoverColor : c.hintColor, alpha));
                x += lw + gap;
            }
            Assets::PopFontPx();
        }
    }

    // ---------------------------------------------------------------- public
    void Register()
    {
        window = SKSEMenuFramework::AddWindow(Render, true);
        if (!window) {
            logger::error("SKSE Menu Framework AddWindow failed: calibration screen disabled");
            return;
        }
        SKSEMenuFramework::SetSection("First Launch Gamma");
        SKSEMenuFramework::AddSectionItem("Brightness", RenderSection);
        SKSEMenuFramework::AddEvent(OnFrameworkEvent, 0.0f);
        SKSEMenuFramework::AddInputEvent(Input::OnInput);
    }

    bool Open(bool isFirstLaunch, bool isInstantBlack)
    {
        if (!window || !Gamma::Init()) {
            return false;
        }
        const auto& c = Config::Get();
        firstLaunch = isFirstLaunch;
        instantBlack = isInstantBlack;
        original = Gamma::Get();
        gamma = std::clamp(original, c.minGamma, c.maxGamma);
        time = fadeOut = holdTime = soundTimer = alphaNow = 0.0f;
        fadeFrom = 1.0f;
        soundTick = Tick(gamma);
        lastHover.clear();
        frames = 0;
        Input::Reset();
        closing = false;
        active = true;
        window->IsOpen = true;
        logger::info("Calibration opened ({}{}), fGamma={:.3f}", firstLaunch ? "first launch" : "menu", instantBlack ? ", instant black" : "", original);
        return true;
    }

    bool AcceptsInput() { return active && !closing; }

    void SetSoundsReady()
    {
        if (!soundsReady.exchange(true)) {
            logger::info("Game loaded: UI sounds enabled");
        }
    }

    void CheckExternalClose()
    {
        if (active && window && !window->IsOpen) {  // SMF closed it (hotkey / its own menu)
            active = false;
            Input::Reset();
            if (!closing) {
                Gamma::Set(original);
                logger::info("Closed externally, fGamma restored to {:.3f}", original);
            }
        }
    }

    void __stdcall Render()
    {
        const auto& c = Config::Get();
        auto&       io = *IG::GetIO();
        const float dt = std::clamp(io.DeltaTime, 0.0f, 0.1f);
        time += dt;
        ++frames;

        // ---- input -> gamma ----
        const float range = c.maxGamma - c.minGamma;
        bool        confirmKey = false, backKey = false;
        if (io.AppFocusLost) {  // alt-tab while holding a key: the key-up never arrives
            Input::holdDir = 0;
            Input::stickX = 0.0f;
        }
        if (!closing && frames > 5) {
            if (int n = Input::pendingSteps.exchange(0); n != 0) SetGamma(gamma + n * c.step);
            if (int dir = Input::holdDir.load(); dir != 0) {
                holdTime += dt;
                if (holdTime > c.holdDelay) SetGamma(gamma + dir * range * c.holdSpeed * dt);
            } else {
                holdTime = 0.0f;
            }
            if (float sx = Input::stickX.load(); std::abs(sx) > 0.25f) SetGamma(gamma + sx * range * c.stickSpeed * dt);
            if (std::abs(io.MouseDelta.x) + std::abs(io.MouseDelta.y) > 2.0f) Input::usingGamepad = false;
            confirmKey = Input::confirmPressed.exchange(false);
            backKey = Input::backPressed.exchange(false) && c.allowBack;
        } else {
            Input::confirmPressed = false;
            Input::backPressed = false;
        }

        // ---- fade ----
        float alpha = c.fadeIn > 0.0f ? Smooth(time / c.fadeIn) : 1.0f;
        if (closing) {
            fadeOut += dt;
            alpha = fadeFrom * (c.fadeOut > 0.0f ? 1.0f - Smooth(fadeOut / c.fadeOut) : 0.0f);
            if (fadeOut >= c.fadeOut) {
                active = false;
                window->IsOpen = false;
                Assets::ReleaseDither();
                return;
            }
        }

        alphaNow = alpha;

        const auto l = MakeLayout();
        if (l.W <= 1.0f || l.H <= 1.0f || l.u <= 0.0f) {  // minimized: nothing to draw
            return;
        }
        IG::SetNextWindowPos(V(l.X, l.Y), IG::ImGuiCond_Always);
        IG::SetNextWindowSize(V(l.W, l.H), IG::ImGuiCond_Always);
        // content fades with `alpha`; the background is solid from frame one when instantBlack
        // instantBlack: solid from frame one, and on close it fades from solid (never snaps down to the
        // content's partial fade-in alpha, which would flash what's underneath)
        float bgAlpha = alpha;
        if (instantBlack) {
            bgAlpha = closing ? (c.fadeOut > 0.0f ? 1.0f - Smooth(fadeOut / c.fadeOut) : 0.0f) : 1.0f;
        }
        IG::PushStyleColor(IG::ImGuiCol_WindowBg, Ui(c.background, bgAlpha));
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowRounding, 0.0f);
        IG::PushStyleVar(IG::ImGuiStyleVar_WindowBorderSize, 0.0f);
        IG::Begin("##FirstLaunchGamma", nullptr,
            IG::ImGuiWindowFlags_NoDecoration | IG::ImGuiWindowFlags_NoMove | IG::ImGuiWindowFlags_NoSavedSettings |
                IG::ImGuiWindowFlags_NoNav | IG::ImGuiWindowFlags_NoScrollWithMouse);
        auto dl = IG::GetWindowDrawList();

        bool        clickedConfirm = false, clickedBack = false;
        std::string hoveredId;
        DrawDecor(dl, l, alpha);
        DrawLogo(dl, l, alpha);
        DrawSlider(dl, l, alpha);
        DrawInstruction(l, alpha);
        DrawHints(dl, l, alpha, clickedConfirm, clickedBack, hoveredId);

        IG::End();
        IG::PopStyleVar(2);
        IG::PopStyleColor();

        // sounds: hover a button, and a tick whenever the slider value changes (like Skyrim's settings sliders)
        if (!closing) {
            if (!hoveredId.empty() && hoveredId != lastHover) Sound(c.soundFocus);
            lastHover = hoveredId;
            soundTimer += dt;
            if (const int tick = Tick(gamma); tick != soundTick && soundTimer >= c.sliderSoundInterval) {
                Sound(c.soundSlider);
                soundTick = tick;
                soundTimer = 0.0f;
            }
        }

        if (!closing) {
            if (clickedConfirm || confirmKey) Close(true);
            else if (clickedBack || backKey) Close(false);
        }
    }

    void __stdcall RenderSection()
    {
        IG::Text("Brightness (fGamma): %.2f", Gamma::Get());
        if (IG::Button("Open calibration screen")) {  // from the menu: normal fade-in
            if (auto mainWin = SKSEMenuFramework::GetMainWindow()) {
                mainWin->IsOpen = false;
            }
            Open(false);
        }
    }

    void __stdcall OnFrameworkEvent(SKSEMenuFramework::Model::EventType type)
    {
        using ET = SKSEMenuFramework::Model::EventType;
        if (type == ET::kOpenMenu && active && !closing && window) {
            window->IsOpen = false;  // SMF menu opened over us: cancel cleanly
        }
        if (type == ET::kBeforeRender || type == ET::kCloseMenu || type == ET::kOpenMenu) {
            CheckExternalClose();
        }
        if (type == ET::kBeforeRender && !active) {
            Assets::ReleaseDither();  // render thread; no-op once freed
        }
    }
}
