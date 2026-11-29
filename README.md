# First Launch Gamma

SKSE plugin for Skyrim SE/AE (1.7.104) that shows a modern "move the slider until the symbol is
barely visible" brightness screen the first time you reach the main menu. It drives the vanilla
`fGamma:Display` setting (Settings > Display > Brightness) and saves it to SkyrimPrefs.ini.

**Requires:** SKSE, Address Library, SKSE Menu Framework 3.

Re-run it from SKSE Menu Framework > First Launch Gamma > Brightness, or set `bCompleted=0`
in `SKSE/Plugins/FirstLaunchGamma.ini`.

## How it works
- Skyrim applies brightness as `pow(x, 1/fGamma)` on its final 8-bit output, so higher = brighter
  (0.6 darkest, 1.0 default, 1.4 brightest). The symbol and grey wedge run through the exact same
  math, so what you see on the calibration screen is what the game outputs.
- The symbol renders at 5/255 at fGamma 1.0 (PLUGE near-black step): barely visible at the vanilla
  default on a correctly set up display.
- ENB presets usually ignore vanilla `fGamma`, so the calibration won't affect ENB output.
- If SkyrimPrefs.ini is read-only (some modlists), the value applies for the session but won't stick.

## Build
GitHub Actions builds on every push to main; tag `v*` to publish a release zip.

## Credits
Font: Barlow Condensed by Jeremy Tribby, SIL Open Font License 1.1 (see `fonts/FirstLaunchGamma-Font-OFL.txt`).
