# Blood Money VR

An unofficial VR mod for the original 2006 Windows version of Hitman: Blood Money. It adds positional head tracking, motion-controlled hands, physical reloads, shoulder holsters, a wrist inventory and first-person views for selected actions.

**Beta 0.1 (build 0.1.8.181)** improves frame pacing, adds experimental **Original (WGC)** capture, refines inventory handling and fixes solid-colour flashes in recorded video.

[Download the installer](https://github.com/andreystashev/hitman-blood-money-vr-showcase/releases/download/v0.1.8.181-beta.1/BloodMoneyVR-0.1.8.181-Setup.exe) · [Release notes](RELEASE-NOTES-0.1.8.181.md) · [Installation](INSTALLATION.md) · [Controls](CONTROLS.md) · [Known issues](STATUS.md)

## Get started

1. Start a supported copy of the original game once, then close it.
2. Run Setup and select the installed HitmanBloodMoney.exe. Setup installs the mod separately.
3. Connect your headset and open **Blood Money VR Settings**. Choose the game, VR connection and renderer, then select **Save & play**.
4. Load a mission, face forward and hold the right stick click for about 0.65 seconds to recenter. Open **Options → VR Modifiers** in the game's main or pause menu to adjust gameplay settings.

The mod runs on Windows x64. Exact executable fingerprints cover supported Steam, GOG and retail editions. Choose Quest Link / Air Link, Virtual Desktop / VDXR, SteamVR or an OpenXR runtime. A supported game and the runtime for your headset are required. The installer includes the mod components and its settings window. Python and FFmpeg are for optional recording.

[Development and build instructions](DEVELOPMENT.md) · [Changelog](CHANGELOG.md) · [Report a bug](https://github.com/andreystashev/hitman-blood-money-vr-showcase/issues/new/choose)

Report the build, mission, equipment, renderer, headset and steps to reproduce. **Collect-Diagnostics.cmd** prepares a local report for review before sharing.

Created by [andreystashev](https://github.com/andreystashev). Research builds on [ReGlacier / ReHitman](https://github.com/ReGlacier/ReHitman). Third-party notices are included in [vendor](vendor/README.md) and [THIRD-PARTY-AUDIO.txt](THIRD-PARTY-AUDIO.txt).
