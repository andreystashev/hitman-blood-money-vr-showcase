# Development

## Build on Windows

Use Windows x64 with Python 3.12 or newer and the 20261006 UCRT release of LLVM-MinGW. The build uses 32-bit binaries for the game and 64-bit binaries for the VR hosts. Install Inno Setup 6 or newer to build Setup. The full build also uses the Oculus PC SDK 1.10 headers. Point `VR_OCULUS_INCLUDE` at the SDK's `LibOVR/Include` directory, which contains `OVR_CAPI.h`.

```powershell
$env:VR_TOOLCHAIN = 'C:\Tools\llvm-mingw-20261006-ucrt-x86_64'
$env:VR_OCULUS_INCLUDE = 'C:\Tools\OculusSDK\LibOVR\Include'
# Optional. Native file fixtures are skipped when this is absent.
$env:VR_GAME_EXE = 'C:\Games\Hitman Blood Money\HitmanBloodMoney.exe'
.\build-vr.ps1 -Module Full -OutputDirectory dist-vr-dev-0.1.8.181 -Jobs 4
.\Check-VR.ps1 -PackageOnly -PackageDirectory dist-vr-dev-0.1.8.181
.\build-installer.ps1 -PackageDirectory dist-vr-dev-0.1.8.181 -ReleaseChannel beta -Preview
```

The preview installer has its own install directory and Windows application identity. Omit `-Preview` to build the regular installer and stage local release artifacts. A Git checkout or a source ZIP with `source-revision.txt` supplies the installer provenance. Native offline fixtures that consume the executable require the corresponding legally installed build. A successful native fixture does not verify a physical headset or audio endpoint.

## Source layout

| Directory | Responsibility |
| --- | --- |
| `src/` | Camera, rendering, transport and VR hosts, launcher, menus, profiles and address verification |
| `hands/src/` | Tracked hand poses, input and aim |
| `interaction/src/` | Item handling, inventory, body movement and physical interactions |
| `reload/src/` | Physical reloads and the reload launcher |
| `installer/` | Installer definition and player guide |
| `scripts/vr_build/` | Build and test targets and dependency tracking |
| `profiles/` | Shipped package defaults |
| `vendor/` | Pinned dependency sources, headers, and redistributables with notices |

The desktop settings window builds from the vendored `vr-mod-shared` headers and a local Blood Money adapter. The game menu writes gameplay options using the same settings model. No private repository checkout or authentication token is needed.

The desktop launcher and OpenXR host can be built without the Oculus SDK headers. Public CI uses this subset to check the launcher, OpenXR, renderers, settings, audio routing, and installer staging.

Run focused checks using `test-vr.ps1 -Test <pattern>`. For a checked incremental package, run `iterate-vr.ps1 -BaseDirectory dist-vr-main` from a Git checkout. Use a new output directory when the game or a VR host is using the existing package.

Log files and build reports are generated locally. The game-specific audio extraction helper reads the user's installed game. Keep any extracted WAV files outside published source and installer payloads.
