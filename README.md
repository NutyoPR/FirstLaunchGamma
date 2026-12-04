# First Launch Gamma

SKSE plugin for Skyrim SE/AE (1.7.104) that shows a modern brightness calibration screen the first
time you reach the main menu: the SKYRIM logo split into three brightness levels, a slider, and
"adjust until the middle letters are barely visible and the first letters disappear". It drives the
vanilla `fGamma` setting (Settings > Display > Brightness) and saves it to SkyrimPrefs.ini.

**Requires:** SKSE, Address Library, SKSE Menu Framework 3,
[ImGui Icons](https://www.nexusmods.com/skyrimspecialedition/mods/114790).

Re-open it any time from SKSE Menu Framework > First Launch Gamma > Brightness.
Controls: Left/Right (or D-pad / left stick / mouse) to adjust, Enter / A to confirm, Esc / B to go back.
Uses Skyrim's own UI sounds (UIMenuFocus, UIMenuPrevNext, UIMenuOK, UIMenuCancel), so UI sound replacers apply.

## How it works
- Skyrim applies brightness as `pow(x, 1/fGamma)` on its final 8-bit output: higher is brighter
  (0.6 darkest, 1.0 default, 1.4 brightest). The logo sections run through the exact same math, so the
  screen shows what the game itself would output at each slider position.
- The slider goes down to where the math gives out (`fMinGamma=Auto`): the point where YR, the brightest
  section meant to vanish, has gone black. Below that the test pattern is all black and the slider would
  do nothing. Default: 0.43, up to 1.4.
- Near black the screen only has whole 8-bit steps, so without help a section jumps 0 → 1 → 2 as you
  move the slider. The logo is ordered-dithered (4×4 pattern, `bDither=1`) so every position shows its
  exact in-between level and the fade is smooth instead of stepping.
- Logo levels at fGamma 1.0: **SK 2/255** (must disappear), **YR 5/255** (barely visible, the ~2% PLUGE
  near-black step), **IM 63/255** (always visible, shows what to look for). Two conditions instead of one
  means the slider can't be overshot in either direction without one of them breaking.
- ENB presets usually ignore vanilla `fGamma`, so the calibration won't affect ENB output.

## For modpacks / customising
Everything visual and behavioural is in `SKSE/Plugins/FirstLaunchGamma/FirstLaunchGamma.ini` (fully commented).
**Don't edit it:** create `SKSE/Plugins/FirstLaunchGamma/Custom.ini` with only the keys you change. It
overrides the defaults and survives updates. Examples:

```ini
; Enderal: own logo, cut into 3 sections
[Logo]
sTexture=Data\Interface\MyPack\Enderal.png
fSection1End=0.30
fSection2End=0.68

; translated text (save as UTF-8)
[Instruction]
sText=Ustaw suwak tak, aby środkowe litery były ledwo widoczne, a pierwsze zniknęły.

[Hints]
sAdjust=Dostosuj
sConfirm=Zatwierdź
sBack=Wstecz
sGamepadIcons=PlayStation
```

- **Images:** one file per image (logo, slider track, slider thumb). The plugin shrinks it to the exact
  on-screen size itself, so one large image stays sharp at every resolution. Logo: white RGBA PNG with
  the shape in the alpha channel; put section cuts in the transparent gaps.
- **Layout:** positions/sizes are design units on a 2560×1440 canvas, scaled to fit and centred on any
  resolution or aspect ratio.
- **Fonts:** `SKSE/Plugins/fonts/<sFontPrefix><size>.ttf` + `.json`; shipped at fixed sizes and only scaled down.
- **Completion state** is stored in `Documents/My Games/<Skyrim>/SKSE/FirstLaunchGamma_State.ini`,
  outside Data, so a modpack can't ship an "already calibrated" state. `bAlwaysShow=1` for testing.
- Log: `Documents/My Games/<Skyrim>/SKSE/FirstLaunchGamma.log`.

## Source layout
`src/Config` INI + state · `src/Gamma` fGamma · `src/Input` keyboard/gamepad · `src/Assets` textures/fonts ·
`src/Screen` layout & drawing · `src/main.cpp` plugin entry. CI builds on every push / PR; tag `v*` for a release zip.

## Credits
Font: Barlow Condensed by Jeremy Tribby, SIL Open Font License 1.1. Slider art: Skyrim's UI Elements (Nexus mod 82169). Icons: ImGui Icons (dependency, not bundled).
Skyrim logo © Bethesda Softworks.
