# First Launch Gamma

SKSE plugin for Skyrim SE/AE (built against 1.7.104) that shows a modern
"adjust until the symbol is barely visible" brightness screen the first time you
reach the main menu. It drives the vanilla `fGamma:Display` setting (same as
Settings > Display > Brightness) and saves it to SkyrimPrefs.ini.

**Requires:** SKSE, Address Library, SKSE Menu Framework 3.

Re-run it any time from SKSE Menu Framework > First Launch Gamma > Brightness,
or set `bCompleted=0` in `SKSE/Plugins/FirstLaunchGamma.ini`.

## Build
GitHub Actions builds on every push to main; tag `v*` to publish a release zip.

## Notes
- In Skyrim a higher `fGamma` is brighter; the slider shows brightness % (right = brighter).
- ENB presets usually ignore vanilla `fGamma`, so the calibration won't affect ENB output.
- If SkyrimPrefs.ini is read-only (some modlists), the value applies for the session but won't stick.
