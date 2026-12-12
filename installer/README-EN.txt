Blood Money VR (@MOD_VERSION@)

REQUIREMENTS / COMPATIBILITY
Windows x64, an installed copy of Hitman: Blood Money, and a VR headset with controllers.
Tested configuration: the Steam edition with Meta Quest and physical Touch controllers,
using Meta Horizon Link over USB Quest Link or Air Link. SteamVR is not required.
The settings also offer Steam Link through SteamVR/OpenXR and Virtual Desktop/VDXR.
This release corrects startup, controller orientation and frame output for these routes.
Complete mission coverage and compatibility with every headset are not claimed.

IF ANTIVIRUS BLOCKS STARTUP
The mod loads its camera and controller DLLs into the game process. Antivirus
software may block LaunchCamera.exe or a DLL. A detection is not automatically
a false positive. If a file disappears or Windows reports error 225/226, check
the exact path in Windows Security > Virus & threat protection > Protection history,
or your antivirus history. Verify the download source and release SHA-256 before
deciding what to do. The launcher does not disable protection, add exclusions
or restore quarantined files. If a failed launch leaves no game window but the
next attempt says the game is running, check Task Manager for HitmanBloodMoney.exe.
Save progress first if the game is still open; retry after resolving the cause.

SETTINGS / CONNECTION CHECK
Open Blood Money VR Settings from the Start menu or desktop, if desktop shortcuts
were selected during setup. Settings-BloodMoney-VR.cmd in the installed mod folder
also opens settings; alternatively, run BloodMoneyVR.exe --settings.
On Connection & game, choose Auto, Meta (Quest Link/Air Link), VDXR, SteamVR or OpenXR
and select the game EXE or game folder. The window shows whether its exact build is
supported. An unknown EXE is not unlocked by saving its path.
Run Check headset with the game closed. Check does not launch the game. With SteamVR
selected, it checks the existing runtime, headset, tracking and standby state without
starting SteamVR. Other connection checks inspect runtime availability; a diagnostic
runtime window may appear and close. Actual headset frames are
confirmed after the game starts. Connection & game allows a custom OpenXR JSON runtime path.
Meta installations are discovered automatically.
Game renderer offers Original, Original (WGC), DXVK and D3D9On12 independently of
the headset connection. Original (WGC) uses system Direct3D 9 and requests windowed
mode at startup. It captures gameplay stereo when each eye image fits on the display. It uses CPU
transport while capture is unavailable and retries automatically. DXVK and D3D9On12
also support GPU transport on compatible configurations.
Two native eye renders from one game update are enabled in this alpha. Incomplete
pairs are held until a fresh complete pair is available. A transient missing
right-eye camera root discards that pair and permits a bounded retry; persistent
render failures fall back to sequential eyes. For troubleshooting, set camera.ini,
[Rendering], SameFrameStereoProbe=0 for sequential rendering in regular Original,
or GPUTransport=0 to disable shared GPU images in DXVK and D3D9On12. Select regular
Original to disable Windows Graphics Capture. Mission and headset coverage remains incomplete.
Changing the connection replaces the previous runtime pin. Explicit modes remain
on their selected runtime; only Auto can fall back from Meta to OpenXR.
Save & play saves settings and starts the mod; Save only saves settings.
Open Options, then VR Modifiers, from the main menu or the pause menu to change
gameplay settings. Options under After Restart apply on the next launch.
Physical crouching and Snap turn are disabled by default.
Physical crouching controls whether lowering the headset requests a native crouch.
Disable it for button-only crouching; head tracking and seated recenter still work.
Punches and gun butt strikes knock out on a deliberate head hit. Body hits cause
a hurt reaction, small nonlethal damage and cumulative incapacitation.
One experimental "Thrown object hits" switch applies the same policy to guns,
mines, magazines and props. Explicit ThrownItemHits overrides the old separate
ThrownItemDamage/ThrownItemKnockout switches, whose enabled values are migrated.
Blade throws retain native behavior.
Coins are excluded from custom NPC hits: no damage, knockout, hurt animation or
assault notification from the mod. Native coin physics and sound distraction
are preserved. To use painkillers or adrenaline, select the item, hold
grip and close inventory. One dose is applied through the game's normal handler
without drawing it or replacing your held weapons. Release grip to cancel.
A hit alone does not reveal a hidden attacker. After reacting, a victim can turn
and recognize a nearby visible source within 2.5 seconds, at most 6 metres from
the hit location and 3 metres from the throw location. The victim's own escape
does not cancel recognition. Walls, field of view, disguise changes and
the victim's state are checked. Distant/hidden hits do not identify their source
automatically. Bystanders must see both source and impact; incapacitating the
victim does not erase another observer's witnessed hit.
An already seen identity is retained until the native NPC logic accepts it,
including while the victim is still playing a hit reaction.
While crouching at an ordinary unlocked door, the menu offers both the keyhole
and a separate Open Door action, without requiring the player to stand up.
Blade swings retain native weapon damage. A right-held fiber wire accepts its
own trigger without a second grip; the game still checks the victim and distance.
The ordinary play shortcut uses the saved game and connection; settings do not
need to be opened for every launch. No system OpenXR registry setting is changed.

STEAM LINK / STEAMVR ON QUEST
1. Open Steam Link on the headset and connect to this PC. A desktop view may appear
   first; keep the connection open.
2. In Blood Money VR Settings, select SteamVR and click Save & play.
3. The launcher starts SteamVR if needed and waits for a real VR connection:
   a running compositor, a connected headset and valid tracking without standby.
   Keep Steam Link connected and do not close SteamVR during this handshake.
4. The modded game starts after the check passes. If the connection is not ready,
   the launcher explains why and offers Retry; no game is started prematurely.
5. Return to the game from the VR dashboard and load a mission. The main menu uses
   a panel; the mission should have stereo, head tracking and tracked hands.

For Quest Link / Air Link, enter the Link PC session and select it in mod settings.
For Virtual Desktop, connect to this PC inside VD and select Virtual Desktop/VDXR
in mod settings. Use Save & play, then the ordinary Blood Money VR play shortcut.
Steam launches the Steam edition automatically; respond to its PC prompt if shown.
No non-Steam game entry or VD library entry is required. If you want an extra Steam
shortcut, point it to BloodMoneyVR.exe in the mod folder. Starting the original
game executable directly does not load this mod.

The launcher checks the exact EXE SHA256 and its native runtime layout. Five known
EXEs are accepted: Steam, the reference PC EXE, retail 1.0 and two Eidos variants.
Executable compatibility does not establish full headset testing for every edition.
Other EXEs need a separate check. The game and VR runtime are not bundled.

INSTALL / FIRST LAUNCH
1. Install the game and launch it normally once; use Steam for the Steam edition.
2. Connect through your chosen VR application, wear the headset and wake both controllers.
3. Run BloodMoneyVR-@MOD_VERSION@-Setup.exe. Confirm the detected game or browse
   to HitmanBloodMoney.exe. Choose a writable mod folder separate from the game folder.
   The installer does not replace game files.
4. Close the ordinary game. Select your connection in mod settings and use Save & play.
   For later launches, use Blood Money VR or BloodMoneyVR.exe in the mod folder.
   Steam launches the Steam edition; other known EXEs start directly.
5. Return to the game from the VR dashboard and keep the game window active on the monitor.
   Headset output starts automatically; the launcher confirms its readiness.
6. Load a mission, face forward and hold the right stick button for about 0.65 seconds
   to recenter. Check that both hands follow the controllers.

Choose the connection in the launcher settings; Play reapplies that saved choice.
Button layouts may differ on other headsets.

VR RUNTIME AND AUDIO SELECTION
New installations use Backend=Auto and AllowBackendFallback=1. The mod first
looks for a connected Meta headset, then uses the active x64 OpenXR runtime.
A persistent Meta startup error permits one switch to OpenXR during this launch.
A temporary tracking interruption or removing an already connected headset does
not by itself cause a switch. Installing or reinstalling restores this build's vr.ini
defaults; Play reapplies the connection retained by the launcher. For Meta, select
Quest Link / Air Link in the mod settings.
The mod does not change Windows' global OpenXR runtime. OpenXR remains experimental.
Loaded modules and headset output readiness are reported separately: readiness
requires fresh tracking, a working runtime, submitted frames and a visible VR session.
Loaded DLLs alone are not a successful VR launch. If output is pending, put on the
headset and return to the game from the VR dashboard. After a runtime error, restore
the connection, focus the game and press F9, or close the game and launch the mod again.
Reconnecting the headset alone does not restart an exited VR host.

In vr.ini [Audio], Output=Auto tries to select an available headset audio output
for the game process, also using a hint from the active VR host, and checks active
audio sessions. An applied preference
does not prove that an existing sound stream moved; a restart or manual output
selection in Windows Volume mixer may be needed. FallbackToDefault=1 keeps the
previous output available when a suitable headset output is unavailable.
Windows' default audio device stays unchanged. Output=Default removes only the
mod-owned stored per-app preference on the next VR launch. Restart the game after
changing audio settings.
The mod does not install drivers or create a missing Meta audio device. If the
headset output is missing from Windows, check the Link connection and audio driver.
Audio selection status is recorded in logs/camera-status.json and camera.log.

META RUNTIME TROUBLESHOOTING
Meta Link may be installed outside the default Program Files folder. The mod
discovers OculusBase, the 32/64-bit installation registry entries and OVRService.
If VR stays flat and a log reports a Meta runtime load failure, include camera.log
and hands-status.json in your report: they identify the attempted paths and errors.
Windows error 126 can mean a missing runtime DLL or one of its dependencies.
An existing DLL with a load failure is not proof that its installation path is wrong.

TOUCH CONTROLS IN THE BETA PROFILE
Left stick: walk and strafe. Click it to toggle running.
Right stick left/right: turn. Enable Snap turn for stepped rotation.
B: toggle crouching. Enable Physical crouching to also crouch with the headset.
Hold right stick click for about 0.65 seconds to recenter.
Left Menu button: pause/back. F6 opens VR options in a menu or pause.
F7 recenters, F9 toggles headset output, and F11 toggles tracked hands.

Grip: take and hold items. Release to drop, or release while swinging to throw.
Support a long gun by gripping its fore-end with your free hand.
Bring a supported optic toward your eye. Use the weapon-hand trigger to fire.
Reach behind either shoulder and release Grip to stow equipment. Return with
an empty hand and squeeze Grip to draw the last item stowed on that shoulder.
Each shoulder holds one long gun. Replacing it drops the previous firearm from
that shoulder. Both long guns are available in the wheel. Returning a long gun
through the wheel uses the shoulder on the same side as the hand. Extra copies
of an identical firearm add their loaded rounds to the shared reserve when
stowed once you have two copies. The wheel shows the original weapon icon and
ammunition count where available. Guards and civilians apply the game's
visibility and disguise rules to carried long guns.

Hold Y to open the action list beside your hand. Browse with the right stick
up/down and release Y to confirm. Tap Y for the action shown at your hand.
To open the inventory wheel, keep holding Y and highlight Inventory at the
top of the list. Scroll with the right stick left/right. Squeeze the chosen
hand's grip to take the highlighted usable item immediately. Release that
grip inside the wheel to return a concealable item. Release Y to close the
wheel. Keep grip held to retain what you took.

Physical reload and Human shield grab are on by default. With Physical
reload off, A starts the original reload and an empty magazine reloads
automatically when reserve ammo is available. With Physical reload on, tap A
to release the right-hand magazine or X for the left-hand one. Take a replacement with
the free hand from the belt-side pouch, seat it in the gun and work the
charging handle, slide or pump when required. Supported mechanisms can also
be operated by holding the corresponding button. Follow the in-game prompt
for revolvers, tube-fed and break-action weapons.

With Human shield grab enabled, approach an eligible standing character
from behind, reach toward their upper back and squeeze a free hand's grip.
Keep grip held to restrain them and use the other hand for equipment.
Release the restraining grip to let go. While restraining a character,
holding Y opens the inventory wheel directly.

PROFILE / LIMITS
Headset-height crouching and snap turn are disabled by default.
Original is the default renderer. Diagnostics recording is off by default.
All missions, weapon combinations and VR setups still need testing.

OPTIONAL RECORDING
With Python and FFmpeg on PATH, run Record-BloodMoney-VR.cmd. Press Shift+F10
to start recording and Shift+F11 to stop and save. These shortcuts play a
confirmation sound. Recordings are written under the mod's recordings folder.
The default MP4 is 1080p at up to 60 FPS with a low-priority CPU encoder.
The recorder sends fresh frames with variable timing through stalls.
2160p mode tries NVIDIA NVENC and falls back to the CPU encoder. For NVENC,
use a current Windows FFmpeg build. To override either setting, use
-Encoder nvenc or -Encoder cpu, and -Ffmpeg <path> to select FFmpeg.
Use Record-VR.ps1 -Resolution 2160p for a 4K MP4, or -Fps 30 for a lower
rate. For full 4K detail, set the game to 3840x2160 as well. Game resolution
and MSAA are set in HitmanBloodMoney.ini beside the game EXE. Antialias 0
reduces the cost of resolving two large eye images. Each clip's FFmpeg log
reports the encoder and number of fresh frames received.

UPDATE / UNINSTALL
Setup replaces the previous registered installation for the current Windows user,
even when a different folder is selected. Every installation, update and reinstall
of the same version replaces all seven mod INIs with this build's supplied files:
camera.ini, vr.ini, hands.ini, reload.ini, mod.ini, weapon-grips.ini and grip-tuning.ini.
Modifiers, camera, VR backend, audio, grips and calibration return to current defaults.
Reapply any personal INI customizations after installation. launcher.ini is rebuilt:
the current wizard supplies the game path and language, connection starts at Auto,
and the renderer uses this installer's default. Previews built with DXVK start with DXVK;
Original remains available in Settings. Select your connection again after setup.
Old and unknown launcher keys are erased. When moving an installation, setup also
removes the previous registered copy's eight known INIs after its uninstaller runs.
Logs and unrelated files remain. Setup's shortcuts point to the new copy.
Restart the game after changing settings. A running old copy blocks the
update until closed.
Manually copied development builds are not deleted automatically.
DebugMeleeInventory is disabled in this alpha's settings.
Items already added to a save are not removed automatically.
Rerun Setup to select a different known game EXE.
Windows Installed Apps removes the mod's binaries, documentation and shortcuts;
settings, logs and unknown files remain.

TROUBLESHOOT / LOCAL DIAGNOSTICS
Check normal game launch, headset connection, physical controllers and game-window
focus. If hands do not track, close the VR dashboard, release all buttons, wake both
controllers and recenter. Logs and status JSON files are stored in the mod's logs/ folder.

Run Collect-Diagnostics.cmd to create a local archive:
diagnostics/BloodMoneyVR-report-<UTC-timestamp>.zip. The command displays its location.
The archive contains report.json and README.txt with selected technical metrics,
numeric settings, mod-file verification results and error categories. Personal paths
are hidden. Raw logs, full INI files, memory dumps, screenshots and game files are not
included automatically. Nothing is uploaded automatically.
Review the archive and share it manually if you wish. Also describe the mission,
the action that caused the problem and your VR runtime.

NEW SETTINGS / UPGRADING FROM ALPHA 1
Setup installs the current defaults. The two-hand wrist inventory is available through Y.
Weapon equip animations are off by default. Enable Equip animations to play
the original draw and put-away animations. With a
revolver's cylinder open, grip beside either hip with the free hand to take
rounds. Dropped revolver rounds disappear after falling and return to reserve.
Sit comfortably and recenter with F7 or hold right-stick click for about 0.65
seconds. Recenter after changing between sitting and standing; no posture checkbox
is needed. mod.ini [Features] PhysicalCrouch=0 disables height-triggered crouching.
B remains the crouch button. mod.ini [Camera] SeatedMode is a legacy fallback only;
an explicit PhysicalCrouch preference takes precedence.
mod.ini [Camera] LedgeFirstPerson=1 uses first-person ledges; 0 uses an observer.
