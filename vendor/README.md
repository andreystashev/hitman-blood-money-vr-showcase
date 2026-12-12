# Vendored dependencies

- `minhook/` contains the MinHook source and license from upstream revision `8af6b4acae5a9388fd742b56fa79ece89d96f823`. The build also provides its notice as `MINHOOK-LICENSE`.
- `vr-mod-shared/` contains the shared headers used by this mod, pinned at `b222e43c335e45c9a71a82bb0300fe6ee63aa7e5`. The game-specific settings adapter is `src/launcher_settings_ui.hpp`.
- `openxr/` and `openvr*` contain headers or loader files used by the VR hosts. `oculus/` contains the Oculus SDK notice. Supply the Oculus headers from a separate SDK installation when building the native Meta components.
- `dxvk-x86/` and `d3d9on12-x86/` contain the pinned renderer files and their notices and provenance. The latter is a selector for the Windows D3D9On12 implementation, with source in `src/d3d9_on12_probe_proxy.cpp`.
- The per-process audio adaptation is documented in `THIRD-PARTY-AUDIO.txt`.
