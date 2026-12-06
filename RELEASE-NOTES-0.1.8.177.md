# Blood Money VR — Alpha 7 (0.1.8.177)

This pre-release updates physical interaction, the in-game interface and first-person mission actions in the original PC release of Hitman: Blood Money.

## What's new

- **Human shield grab** is an optional modifier. Approach an eligible character from behind and grip their upper back with a free hand. Keep that grip held to restrain them. Your other hand can use equipment and holding Y opens the inventory wheel while restraining.
- **Physical reload** is an optional modifier for supported weapons. It adds magazine and ammunition handling, charging handles, slides and pumps. Conventional button and empty-magazine reloads are the default.
- The interface uses original game widgets for supported action labels and reticles. Dual-wielded weapons use their own reticle types. Subtitles use the game's text and scaling adapted for both eyes.
- The **inventory wheel** follows the hand and uses original item models where available. It lets you equip or return items during gameplay. Shoulder holsters are a separate way to store and retrieve concealable equipment. Ordinary carry containers consolidate duplicate Place and Retrieve rows.
- More actions use first-person cameras, including supported climbs, lockpicking, outfit changes and body disposal. Climbing through an elevator hatch uses a steadier view and shares the game update between eyes during the stable climb phase.
- OpenXR keeps completed stereo pairs more consistently and checks the Windows audio endpoint off the frame thread. A tracking-origin change rebases the view when the runtime provides a valid transform. The video host reconnects automatically when new calibration is required.

## Controls at a glance

- **Left stick** moves. **Right stick** turns or browses the active list. **B** crouches. Hold the right stick click for about 0.65 seconds to recenter.
- **Grip** picks up and holds equipment. Release to drop or release while swinging to throw. Behind the shoulder, release to stow a concealable item or squeeze with an empty hand to retrieve it.
- **Y** taps the primary action. Hold **Y**, navigate with the right stick up/down, then release to confirm a row. Hold Y on the top **Inventory** row to use the wheel. Browse it with the right stick left/right. Grip takes the selected item into that hand. Releasing grip inside the wheel returns a concealable item.
- **A** requests a normal right-hand reload. In physical mode, tap **A** for the right-hand magazine or **X** for the left, then use the free hand to load and chamber as appropriate.

Enable **Physical reload** or **Human shield grab** in **Blood Money VR Settings → Modifiers** or the game's **Options → VR Modifiers**. Both start off. **Right stick inventory**, optional crosshair, snap turn and physical crouching can be adjusted separately.

## Install or update

Close the game and VR helpers, then run `BloodMoneyVR-0.1.8.177-Setup.exe` from the release assets. Setup updates the mod's registered installation and resets its seven configuration files and launcher preferences to the supplied defaults. Reapply personal settings after the update. Game files and saves are preserved.

[Installation](https://github.com/andreystashev/hitman-blood-money-vr-showcase/blob/main/INSTALLATION.md) · [Full controls](https://github.com/andreystashev/hitman-blood-money-vr-showcase/blob/main/CONTROLS.md) · [Known issues](https://github.com/andreystashev/hitman-blood-money-vr-showcase/blob/main/STATUS.md)

This is an alpha. Automated and selected in-game checks cover important paths, while some missions, weapon variants, headsets and runtimes still need hands-on testing. Original is the default renderer. DXVK and experimental D3D9On12 are available in Settings.
