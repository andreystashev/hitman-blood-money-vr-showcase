"""One build/test catalogue shared by development scripts and release packaging.

Native adapters stay x86. Portable logic and IPC contracts run in both ABIs.
Add a test here, rather than copying compiler commands into several scripts.
"""
from dataclasses import dataclass
import os


MODULES = ("Camera", "Rendering", "Controls", "Settings", "Hands", "Weapons",
           "Interaction", "Reload", "Tracking", "IPC", "Launchers", "Integration")


@dataclass(frozen=True)
class Target:
    name: str
    modules: tuple
    sources: tuple = ()
    arch: str = "x86"
    flags: tuple = ("-Wall", "-Wextra", "-Werror")
    includes: tuple = ()
    link: tuple = ()
    hooks: bool = False
    output: str = ""  # Nonempty for package components; tests live in the cache.
    test: bool = False
    args: tuple = ()
    needs: tuple = ()
    copies: tuple = ()  # (artifact name, relative path in this test's fixture).
    assets: tuple = ()  # (repository path, relative path beside the artifact).
    exclusive: bool = False
    expected: int = 0
    verifier: str = ""
    requires_game: bool = False  # Read-only inspection of an installed executable.


def catalogue():
    targets = {}

    def add(name, modules, sources=(), **kw):
        targets[name] = Target(name, tuple(modules.split()), tuple(sources), **kw)
        return name

    def portable(name, modules, sources, **kw):
        for arch in ("x86", "x64"):
            add(name + "." + arch, modules, sources, arch=arch, test=True, **kw)

    mh = ("vendor/minhook/include",)
    sdk = ("vendor",)
    ovr = sdk + (os.environ.get("VR_OCULUS_INCLUDE") or "tools/oculus-sdk/LibOVR/Include",)
    native = ("src", "hands/src", "vendor/minhook/include")
    relaxed = ("-Wall", "-Wextra")
    openvr = (("vendor/openvr_api.dll", "openvr_api.dll"),)
    dxvk = tuple(("vendor/dxvk-x86/" + name, "renderer-dxvk-x86/" + name)
                 for name in ("d3d9.dll", "LICENSE", "provenance.json")) + tuple(
        ("vendor/d3d9on12-x86/" + name, "renderer-d3d9on12-x86/" + name)
        for name in ("d3d9.dll", "NOTICE.txt", "provenance.json"))
    # An explicit execution level also disables Windows' filename-based
    # installer detection (e.g. the installed.launcher-test fixture).
    invoker = ("-Wl,--Xlink=/manifest:embed",
               "-Wl,--Xlink=/manifestuac:level='asInvoker' uiAccess='false'")
    # Named subclass helpers and themed native controls require comctl32 v6.
    launcher_manifest = invoker + ("-Wl,--Xlink=/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'",)
    add("camera.dll", "Camera Rendering Settings", tuple("src/" + n + ".cpp" for n in
        ("camera", "audio_route", "vr_settings", "native_modifiers", "aim_ui", "camera_policy", "inventory_weapon_visibility", "meta_tracker",
         "d3d9_capture", "d3d9_wgc_capture", "post_filter_temporal", "vr_bridge", "stereo_snapshot", "native_ui_draw", "native_wrist_hud", "world_sprite_gpu", "world_billboard_native", "grip_editor_ui", "vr_context_ui_draw", "pickup_outline_native")), flags=relaxed,
        includes=ovr + mh, hooks=True,
        link=("-shared", "vendor/openvr_api.lib", "-lbcrypt", "-ladvapi32", "-ld3d9", "-lgdi32", "-lole32", "-luuid", "-ldsound"),
        output="BloodMoneyCamera.dll", assets=openvr)
    add("camera.launcher", "Launchers", ("src/launcher.cpp",), flags=relaxed,
        includes=sdk, link=("-municode", "vendor/openvr_api.lib", "-lbcrypt", "-ladvapi32"),
        output="LaunchCamera.exe", assets=openvr + dxvk)
    add("installed.launcher", "Launchers Settings", ("src/installed_launcher.cpp",), flags=relaxed,
        link=("-municode", "-mwindows", "-lbcrypt", "-luser32", "-lshell32", "-lgdi32", "-ladvapi32", "-lcomdlg32", "-lcomctl32", "-lole32") + launcher_manifest, output="BloodMoneyVR.exe",
        assets=(("Settings-BloodMoney-VR.cmd", "Settings-BloodMoney-VR.cmd"),
                ("Play-BloodMoney-VR.cmd", "Play-BloodMoney-VR.cmd")) + dxvk)
    add("installed.launcher-test.x86", "Launchers", ("src/installed_launcher_test.cpp",), flags=relaxed,
        test=True, link=("-lbcrypt", "-luser32", "-lshell32", "-lgdi32", "-ladvapi32", "-lcomdlg32", "-lcomctl32", "-lole32") + launcher_manifest)
    add("settings.shared-adapter.x86", "Settings Launchers", ("src/launcher_shared_adapter_test.cpp",),
        flags=relaxed, test=True, link=("-lbcrypt", "-luser32", "-lshell32", "-lgdi32", "-ladvapi32", "-lcomdlg32", "-lcomctl32", "-lole32") + launcher_manifest)
    add("settings.launcher-model.x86", "Settings Launchers", ("src/launcher_settings_model_test.cpp",), test=True)
    portable("diagnostics.performance", "Camera Rendering Settings", ("src/performance_log_test.cpp",), link=("-lbcrypt",))
    portable("controls.snap-turn", "Controls Hands Camera", ("src/snap_turn_test.cpp",))
    portable("render.renderer-switch", "Rendering Launchers Settings", ("src/game_renderer_test.cpp",),
        link=("-lbcrypt", "-ladvapi32"),
        assets=(("vendor/dxvk-x86/d3d9.dll", "dxvk-test-d3d9.dll"),
                ("vendor/d3d9on12-x86/d3d9.dll", "on12-test-d3d9.dll"),
                ("vendor/dxvk-x86/LICENSE", "dxvk-test-LICENSE")))
    portable("render.wgc-ipc", "Rendering", ("src/wgc_frame_ipc_test.cpp",))
    add("settings.launcher-connection.x86", "Settings Launchers", ("src/launcher_connection_test.cpp",), test=True,
        link=("-lbcrypt", "-ladvapi32"))
    add("installer.hold.fixture", "Launchers", ("src/installed_hold_fixture.cpp",),
        link=("-municode",) + invoker, output="HoldFixture.exe")
    add("camera.probe", "Tracking", ("src/meta_probe.cpp", "src/meta_tracker.cpp"),
        flags=relaxed, includes=ovr, link=("-municode", "-ladvapi32"), output="MetaHeadTracking.exe")
    add("vr.host", "Rendering", ("src/vr_host.cpp",), arch="x64", flags=relaxed,
        includes=ovr, link=("-municode", "-ld3d11", "-ldxgi", "-luuid", "-ladvapi32"), output="MetaVRHost.exe")
    add("vr.openxr-host", "Rendering", ("src/openxr_host.cpp",), arch="x64", flags=relaxed,
        includes=sdk, link=("-municode", "-ld3d11", "-ldxgi", "-lole32", "-luuid"), output="OpenXRVRHost.exe",
        assets=(("vendor/openxr_loader.dll", "openxr_loader.dll"),
                ("vendor/OPENXR-LICENSE", "OPENXR-LICENSE"),
                ("vendor/JSONCPP-LICENSE", "JSONCPP-LICENSE")))
    add("hands.dll", "Hands Controls Weapons Interaction Settings", tuple("hands/src/" + n + ".cpp" for n in
        ("hands_dll", "hands_game", "hands_aim", "hands_native_laser", "hands_scope", "hands_input", "weapon_grip_editor")) +
        tuple("interaction/src/" + n + ".cpp" for n in
        ("interaction_runtime", "interaction_game", "interaction_logic", "body_grab", "native_body_disposal", "npc_loot", "prop_grab", "physical_melee", "melee_audio", "melee_debug_inventory", "native_hostage", "native_elevator", "native_context_menu", "independent_weapon", "independent_weapon_pair", "native_knife_throw")),
        flags=relaxed, includes=("src",) + mh, hooks=True,
        link=("-shared", "-lbcrypt", "-ladvapi32", "-luser32", "-ldsound"), output="BloodMoneyHands.dll")
    add("hands.launcher", "Launchers", ("hands/src/hands_launcher.cpp",), flags=relaxed,
        includes=("src",), link=("-municode", "-lbcrypt"), output="LaunchHands.exe")
    add("touch.tracking", "Tracking", ("hands/src/hands_tracking_probe.cpp", "hands/src/hands_tracking.cpp"),
        includes=ovr, link=("-municode", "-ladvapi32"), output="MetaTouchTracking.exe")
    add("touch.input", "Controls Tracking", ("hands/src/hands_input_host.cpp", "hands/src/hands_input.cpp"),
        arch="x64", link=("-municode", "-luser32"), output="TouchInput.exe")
    add("hands.relay", "Tracking", ("hands/src/hands_relay.cpp",), arch="x64", includes=ovr + mh,
        hooks=True, link=("-shared", "-lshell32"), output="BloodMoneyHandsRelay64.dll")
    add("relay.launcher", "Tracking Launchers", ("hands/src/hands_relay_launcher.cpp",), arch="x64",
        link=("-municode", "-ladvapi32"), output="HandsRelay.exe")
    add("reload.dll", "Reload Settings", tuple("reload/src/" + n + ".cpp" for n in
        ("reload_dll", "reload_game", "reload_logic", "reload_pose", "reload_visual", "native_magazine")),
        includes=native, hooks=True, link=("-shared", "-lbcrypt", "-ld3d9", "-luser32", "-lgdi32", "-ldsound"),
        output="BloodMoneyReload.dll")
    add("reload.launcher", "Launchers", ("reload/src/reload_launcher.cpp",), includes=("src",),
        link=("-municode", "-lbcrypt", "-ladvapi32"), output="LaunchReload.exe")

    # Camera, renderer, settings, controls: separately selectable, without IK/reload fixtures.
    portable("profile.identity", "Launchers Camera Hands Interaction Reload", ("src/profile_test.cpp",), link=("-lbcrypt",))
    portable("profile.runtime", "Launchers Camera Hands Interaction Reload", ("src/game_runtime_test.cpp",), link=("-lbcrypt",))
    portable("profile.address", "Launchers Camera Hands Interaction Reload", ("src/game_address_test.cpp",), link=("-lbcrypt",))
    portable("profile.layout", "Launchers Camera Hands Interaction Reload", ("src/game_layout_test.cpp",), link=("-lbcrypt",))
    portable("profile.signature", "Launchers Camera Hands Interaction Reload", ("src/game_signature_test.cpp",), link=("-lbcrypt",))
    add("profile.runtime-inspector", "Launchers", test=True, verifier="scripts/inspect-game-runtime_test.py")
    add("installer.payload", "Launchers", test=True, verifier="scripts/stage-installer_test.py")
    add("installer.public-release", "Launchers", test=True, verifier="scripts/stage-public-release_test.py")
    add("installer.openxr-package", "Launchers Rendering", test=True, verifier="scripts/test_openxr_package.py")
    add("installer.workflow", "Launchers", test=True, verifier="scripts/verify-installer-workflow.py")
    portable("controls.pouches", "Controls Interaction Reload", ("src/pouch_controls_test.cpp",))
    portable("runtime.cost", "Interaction Hands", ("src/runtime_cost_test.cpp",))
    portable("runtime.paths", "Launchers Camera Hands Reload", ("src/runtime_paths_test.cpp",), exclusive=True)
    add("diagnostics.privacy", "Launchers Settings", test=True, verifier="scripts/diagnostics_test.py")
    portable("interaction.tools", "Interaction Controls", ("interaction/src/immersive_tool_logic_test.cpp",))
    add("camera.math.x86", "Camera", ("src/math_test.cpp",), test=True, flags=())
    add("camera.native-controls.x86", "Camera Controls", ("src/native_action_controls_test.cpp",), test=True)
    add("camera.scripted-view.x86", "Camera Rendering", ("src/scripted_camera_test.cpp",), test=True)
    add("camera.optic-render.x86", "Camera Rendering Weapons", ("src/optic_render_test.cpp",), test=True)
    add("camera.finisher-view.x86", "Camera Rendering", ("src/finisher_view_test.cpp",), test=True)
    add("camera.traversal-view.x86", "Camera Rendering", ("src/traversal_view_test.cpp",), test=True)
    portable("render.bink-capture", "Camera Rendering", ("src/bink_capture_test.cpp",))
    add("camera.body-visibility.x86", "Camera Rendering", ("src/body_action_visibility_test.cpp",), test=True)
    add("camera.inventory-visibility.x86", "Camera Rendering", ("src/inventory_weapon_visibility_test.cpp",), test=True, includes=mh, hooks=True)
    add("camera.firstperson-torso.x86", "Camera Rendering", ("src/firstperson_torso_test.cpp",), test=True)
    add("camera.native-sneak-idle.x86", "Camera Controls", ("src/native_sneak_idle_test.cpp",), test=True)
    portable("hands.torso-pose", "Hands Camera", ("src/torso_pose_test.cpp",))
    add("interaction.knife-native.x86", "Interaction", ("interaction/src/native_knife_throw.cpp", "interaction/src/native_knife_throw_test.cpp"),
        test=True, includes=mh, hooks=True)
    add("interaction.context-discovery.x86", "Interaction", ("interaction/src/native_body_disposal_perf_test.cpp",), test=True)
    add("interaction.body-grab.x86", "Interaction", ("interaction/src/body_grab_test.cpp",), test=True)
    add("interaction.elevator-native.x86", "Interaction", ("interaction/src/native_elevator_test.cpp",), test=True)
    portable("interaction.elevator", "Interaction Reload Camera", ("src/elevator_transport_test.cpp",))
    portable("interaction.throw-witness", "Interaction", ("interaction/src/throw_witness_logic_test.cpp",))
    portable("interaction.prop-grab", "Interaction", ("interaction/src/prop_grab_logic_test.cpp",))
    portable("hands.captive-pose", "Hands Interaction", ("hands/src/hands_captive_pose_test.cpp",))
    portable("interaction.hostage", "Interaction", ("interaction/src/hostage_logic_test.cpp",))
    add("interaction.context-menu.x86", "Interaction Controls Camera", ("interaction/src/native_context_menu_test.cpp",), test=True, includes=mh, hooks=True)
    add("interaction.hostage-native.x86", "Interaction", ("interaction/src/native_hostage_test.cpp",), test=True, includes=mh, hooks=True)
    add("interaction.prop-native.x86", "Interaction", ("interaction/src/prop_grab_native_test.cpp",), test=True)
    portable("camera.requiem", "Camera Controls", ("src/requiem_test.cpp",))
    portable("camera.transitions", "Camera Controls Hands", ("src/view_transition_test.cpp",))
    portable("ui.policy", "Camera Rendering Controls", ("src/game_ui_test.cpp",))
    portable("render.ui-plane", "Camera Rendering", ("src/ui_plane_test.cpp",))
    add("render.ui-draw.x86", "Camera Rendering", ("src/native_ui_draw_test.cpp", "src/world_sprite_gpu.cpp"),
        test=True, includes=mh, hooks=True, link=("-ld3d9",))
    portable("camera.crouch", "Camera Controls", ("src/crouch_policy_test.cpp",))
    add("camera.policy.x86", "Camera", ("src/camera_policy_test.cpp",), test=True,
        flags=relaxed, includes=mh, hooks=True)
    for order in ("hands-first", "camera-first"):
        add("integration.native-hooks-" + order + ".x86", "Integration Camera Hands",
            ("src/native_hook_coordination_test.cpp", "src/camera_policy.cpp", "hands/src/hands_game.cpp"),
            test=True, includes=mh, hooks=True, args=(order,))
    add("render.post-filter.x86", "Rendering Camera", ("src/post_filter_temporal_test.cpp",), test=True, includes=mh, hooks=True, link=("-Wl,--image-base,0x10000000,--disable-dynamicbase",))
    add("render.pipeline.x86", "Rendering", ("src/frame_pipeline_test.cpp",), test=True)
    portable("render.capture-sizing", "Rendering", ("src/capture_sizing_test.cpp",))
    add("render.world-sprite.x86", "Rendering Camera", ("src/world_sprite_gpu_test.cpp", "src/world_sprite_gpu.cpp"),
        test=True, link=("-ld3d9", "-luser32"), exclusive=True)
    add("render.world-scatter.x86", "Rendering Camera", ("src/world_scatter_gpu_test.cpp", "src/world_sprite_gpu.cpp"),
        test=True, link=("-ld3d9", "-luser32"), exclusive=True)
    portable("render.world-billboard", "Rendering Camera", ("src/world_billboard_test.cpp",))
    add("render.world-billboard-native.x86", "Rendering Camera", ("src/world_billboard_native_test.cpp",),
        test=True, includes=mh, hooks=True)
    add("render.capture.x86", "Rendering", ("src/d3d9_capture_test.cpp",), test=True,
        includes=mh, hooks=True, link=("-ld3d9",))
    add("render.capture-live.x86", "Rendering", ("src/d3d9_capture_live_test.cpp",), test=True,
        includes=mh, hooks=True, link=("-ld3d9", "-luser32"), exclusive=True)
    add("render.capture-dxvk.x86", "Rendering", ("src/d3d9_capture_live_test.cpp",), test=True,
        includes=mh, hooks=True, link=("-ld3d9", "-luser32"), args=("--dxvk",), exclusive=True,
        assets=(("vendor/dxvk-x86/d3d9.dll", "dxvk-test-d3d9.dll"),))
    # Isolated research fixtures only. No On12 DLL is staged into a mod package
    # or installed beside a user's game by the normal renderer switch.
    add("render.on12-proxy.fixture", "", ("src/d3d9_on12_probe_proxy.cpp",),
        flags=("-Wall", "-Wextra", "-Werror", "-Wno-dll-attribute-on-redeclaration"),
        link=("-shared", "-Wl,--kill-at"))
    add("render.on12-capture.x86", "Rendering", ("src/d3d9_capture_live_test.cpp",),
        test=True, includes=mh, hooks=True, link=("-ld3d9", "-luser32"), exclusive=True,
        needs=("render.on12-proxy.fixture",), args=("{artifact:render.on12-proxy.fixture}",))
    add("render.on12-consumer.x64", "", ("src/d3d9_on12_probe.cpp",), arch="x64",
        link=("-municode", "-ld3d11", "-ld3d12", "-ldxgi", "-luuid"))
    add("render.gpu-ring-consumer.x64", "", ("src/gpu_frame_live_test.cpp",), arch="x64", flags=relaxed, includes=sdk,
        link=("-municode", "-ld3d11", "-ld3d12", "-ldxgi", "-lole32", "-luuid"))
    add("render.gpu-headless-host.x64", "", ("src/gpu_frame_headless_host.cpp",), arch="x64", flags=relaxed, includes=sdk,
        link=("-municode", "-ld3d11", "-ldxgi", "-lole32", "-luuid"))
    add("render.gpu-ring.x86", "Rendering IPC", ("src/gpu_frame_live_test.cpp",), test=True, includes=mh,
        link=("-municode", "-ld3d11", "-ld3d12", "-ldxgi", "-luuid"),
        needs=("render.gpu-ring-consumer.x64", "render.gpu-headless-host.x64"), exclusive=True, args=("{artifact:render.gpu-ring-consumer.x64}",))
    for mode in ("gpu", "cpu"):
        add("render.on12-transport-"+mode+".x86", "Rendering", ("src/d3d9_on12_probe.cpp",),
            test=True, link=("-municode", "-ld3d11", "-ld3d12", "-ldxgi", "-luuid"),
            needs=("render.on12-consumer.x64",), exclusive=True,
            args=("{artifact:render.on12-consumer.x64}", "96", "64", "30", mode))
    for fault in ("corrupt", "stall"):
        add("render.on12-reject-"+fault+".x86", "Rendering", ("src/d3d9_on12_probe.cpp",),
            test=True, link=("-municode", "-ld3d11", "-ld3d12", "-ldxgi", "-luuid"),
            needs=("render.on12-consumer.x64",), exclusive=True, expected=17,
            args=("{artifact:render.on12-consumer.x64}", "96", "64", "30", "gpu", fault))
    add("render.host.x64", "Rendering", ("src/vr_host_test.cpp",), test=True, arch="x64",
        flags=relaxed, includes=ovr, link=("-ld3d11", "-ldxgi", "-luuid", "-ladvapi32"), exclusive=True)
    add("render.openxr-host.x64", "Rendering", ("src/openxr_host_test.cpp",), test=True, arch="x64",
        flags=relaxed, includes=sdk, link=("-ld3d11", "-ldxgi", "-lole32", "-luuid"), exclusive=True)
    portable("runtime.backend", "Camera Tracking", ("src/vr_backend_test.cpp",), link=("-ladvapi32",))
    portable("audio.route", "Camera Settings Tracking", ("src/audio_route_test.cpp", "src/audio_route.cpp"), link=("-lole32", "-luuid", "-ldsound"), exclusive=True)
    portable("ipc.audio-hint", "Camera Rendering IPC", ("src/audio_hint_test.cpp",))
    for arch in ("x86", "x64"):
        fixture="runtime.meta-fixture."+arch
        add(fixture, "", ("src/meta_runtime_fixture.cpp",), arch=arch, link=("-shared",))
        add("runtime.meta-loader."+arch, "Camera Tracking Rendering", ("src/meta_runtime_test.cpp",),
            arch=arch, test=True, link=("-ladvapi32",), needs=(fixture,), args=("{artifact:"+fixture+"}",))
    portable("runtime.tracking-reader", "Camera Tracking IPC", ("src/runtime_tracking_test.cpp",), link=("-ladvapi32",))
    add("settings.options.x86", "Settings Controls Reload", ("src/vr_options_test.cpp",), test=True)
    add("settings.persistence.x86", "Settings", ("src/vr_settings_test.cpp", "src/vr_settings.cpp"),
        test=True, link=("-ld3d9", "-lgdi32"), exclusive=True)
    portable("ipc.bridge", "IPC Rendering", ("src/vr_bridge_test.cpp",), includes=mh)
    add("ipc.transport-reader.x64", "", ("src/vr_ipc_transport_test.cpp",), arch="x64", includes=mh, link=("-municode",))
    add("ipc.transport.x86", "IPC Rendering", ("src/vr_ipc_transport_test.cpp",), test=True,
        link=("-municode",), includes=mh, needs=("ipc.transport-reader.x64",),
        args=("{artifact:ipc.transport-reader.x64}",), exclusive=True)
    portable("ipc.vr-math", "IPC Camera", ("src/vr_math_test.cpp",), flags=relaxed)

    # Hands/IK, weapon direction/grip/scopes, input mapping, native inventory adapters.
    portable("render.pickup-outline", "Interaction Rendering", ("src/pickup_outline_math_test.cpp",))
    add("render.pickup-outline-cache.x86", "Rendering Camera Interaction", ("src/pickup_outline_native_cache_test.cpp",),
        test=True, includes=mh, hooks=True, link=("-ld3d9",))
    portable("render.stereo-pose", "Rendering Camera Hands", ("src/stereo_pose_test.cpp",))
    portable("hands.surface-contact", "Hands Interaction", ("hands/src/hand_contact_test.cpp",))
    add("render.pickup-outline-gpu.x86", "Interaction Rendering", ("src/pickup_outline_render_test.cpp", "src/native_ui_draw.cpp", "src/world_sprite_gpu.cpp"),
        test=True, hooks=True, includes=("vendor/minhook/include",), link=("-ld3d9", "-ld3dcompiler", "-luser32"), exclusive=True)
    for name, modules, source in (
        ("hands.body", "Hands Camera", "body_tracking_test"),
        ("hands.room-scale", "Hands Camera", "room_scale_test"),
        ("hands.math", "Hands", "hands_math_test"),
        ("weapons.grip", "Weapons Hands", "hands_weapon_grip_test"),
        ("weapons.scope-logic", "Weapons", "hands_scope_logic_test")):
        portable(name, modules, ("hands/src/" + source + ".cpp",))
    portable("controls.input", "Controls", ("hands/src/hands_input_test.cpp", "hands/src/hands_input.cpp"),
        link=("-luser32",), exclusive=True)
    portable("controls.lists", "Controls Interaction", ("hands/src/hands_list_input_test.cpp", "hands/src/hands_input.cpp"),
        link=("-luser32",))
    portable("controls.menus", "Controls", ("hands/src/hands_menu_input_test.cpp", "hands/src/hands_input.cpp"),
        link=("-luser32",))
    portable("tracking.decoder", "Tracking", ("hands/src/hands_tracking_test.cpp",), includes=ovr)
    portable("controls.helper", "Controls IPC", ("hands/src/hands_input_host_test.cpp", "hands/src/hands_input.cpp"),
        link=("-municode", "-luser32"), needs=("touch.input",),
        args=("{artifact:touch.input}",), exclusive=True)
    add("hands.game.x86", "Hands", ("hands/src/hands_game_test.cpp", "hands/src/hands_game.cpp"),
        test=True, flags=("-Wall", "-Wextra", "-Werror", "-DHANDS_GAME_TEST"), includes=mh, hooks=True)
    add("weapons.scope-game.x86", "Weapons", ("hands/src/hands_scope_game_test.cpp",),
        test=True, includes=("src",) + mh, hooks=True)
    add("weapons.aim.x86", "Weapons", ("hands/src/hands_aim_test.cpp", "hands/src/hands_aim.cpp", "hands/src/hands_native_laser.cpp"),
        test=True, flags=("-Wall", "-Wextra", "-Werror", "-DHANDS_AIM_TEST"), includes=mh,
        hooks=True, link=("-Wl,--image-base,0x10000000,--disable-dynamicbase",))
    add("weapons.native-laser.x86", "Weapons Rendering", ("hands/src/hands_native_laser_test.cpp", "hands/src/hands_native_laser.cpp"),
        test=True, includes=mh, hooks=True)
    add("weapons.native-laser-profile", "Weapons Rendering", test=True,
        verifier="hands/verify-native-laser.py", requires_game=True)
    add("weapons.crosshair.x86", "Weapons", ("src/aim_ui_test.cpp", "src/aim_ui.cpp"),
        test=True, flags=relaxed, includes=mh, hooks=True,
        link=("-Wl,--image-base,0x400000,--disable-dynamicbase", "-ld3d9"))
    add("interaction.references.x86", "Interaction Hands", ("interaction/src/native_reference_guard_test.cpp", "interaction/src/independent_weapon.cpp", "interaction/src/independent_weapon_pair.cpp"),
        test=True, includes=mh, hooks=True, link=("-lbcrypt", "-luser32"))
    portable("ui.context", "Interaction Camera", ("src/vr_context_ui_logic_test.cpp",))
    add("ui.native-context.x86", "Interaction Controls Camera", ("src/native_context_actions_test.cpp",), test=True)
    portable("ui.pda-physics", "Interaction", ("src/pda_physics_test.cpp",))
    add("ui.context-gpu.x86", "Camera Rendering", ("src/vr_context_ui_draw_test.cpp",), test=True,
        link=("-ld3d9", "-lgdi32"), exclusive=True)
    portable("interaction.logic", "Interaction", ("interaction/src/interaction_logic.cpp", "interaction/src/interaction_logic_test.cpp"))
    add("interaction.melee-native.x86", "Interaction Weapons", ("interaction/src/physical_melee_test.cpp",), test=True, includes=mh, hooks=True)
    add("interaction.npc-loot.x86", "Interaction", ("interaction/src/npc_loot_test.cpp",), test=True)
    add("interaction.melee-inventory.x86", "Interaction", ("interaction/src/melee_debug_inventory_test.cpp",), test=True)
    portable("interaction.melee-audio", "Interaction Weapons", ("interaction/src/melee_audio_test.cpp",))
    add("interaction.stun-audio.x86", "Interaction Weapons", ("interaction/src/melee_audio_playback_test.cpp",),
        test=True, link=("-ldsound", "-luser32"))
    portable("interaction.physical-melee", "Interaction Weapons", ("interaction/src/physical_melee_logic_test.cpp",))
    portable("interaction.math", "Interaction", ("interaction/src/interaction_math_test.cpp",))
    portable("interaction.scene-scan", "Interaction", ("interaction/src/scene_item_scan_test.cpp",))
    portable("interaction.action-events", "Interaction", ("interaction/src/native_action_events_test.cpp",))
    portable("interaction.throw", "Interaction Weapons", ("interaction/src/throw_motion_test.cpp",))
    add("interaction.game.x86", "Interaction", ("interaction/src/interaction_game.cpp", "interaction/src/independent_weapon.cpp", "interaction/src/independent_weapon_pair.cpp", "interaction/src/interaction_game_test.cpp"),
        test=True, flags=("-Wall", "-Wextra", "-Werror", "-DINTERACTION_GAME_TEST", "-DINTERACTION_DROP_GUARD_TEST"), includes=mh, hooks=True, link=("-lbcrypt", "-luser32"))
    add("interaction.independent-weapon.x86", "Interaction Weapons", ("interaction/src/independent_weapon_test.cpp",), test=True)
    add("interaction.independent-pair.x86", "Interaction Weapons", ("interaction/src/independent_weapon_pair_test.cpp",), test=True)
    add("interaction.runtime.x86", "Interaction", ("interaction/src/interaction_runtime.cpp",
        "interaction/src/interaction_logic.cpp", "interaction/src/interaction_runtime_test.cpp", "hands/src/weapon_grip_editor.cpp"), test=True, flags=("-DINTERACTION_RUNTIME_TEST",), link=("-luser32",))

    portable("weapons.grip-profile", "Weapons Hands Settings", ("hands/src/weapon_grip_profile_test.cpp",))
    portable("weapons.grip-tuning", "Weapons Hands Settings", ("hands/src/weapon_grip_tuning_test.cpp",))
    portable("weapons.grip-editor", "Weapons Controls Settings", ("hands/src/weapon_grip_editor_test.cpp", "hands/src/weapon_grip_editor.cpp"))

    # Physical reload remains selectable independently of the stable button path.
    portable("reload.logic", "Reload", ("reload/src/reload_logic.cpp", "reload/src/reload_logic_test.cpp"))
    portable("reload.button", "Reload Controls", ("reload/src/reload_button_test.cpp",))
    portable("reload.cartridges", "Reload", ("reload/src/reload_logic.cpp", "reload/src/physical_cartridges_test.cpp"))
    portable("reload.magazines", "Reload", ("reload/src/physical_magazines_test.cpp", "reload/src/reload_logic.cpp"))
    portable("reload.casings", "Reload", ("reload/src/casing_flight_test.cpp",))
    portable("reload.wave", "Reload", ("reload/src/reload_wave_test.cpp",))
    add("reload.configuration.x86", "Reload Settings", ("reload/src/reload_configuration_test.cpp",), test=True)
    add("reload.native-magazine.x86", "Reload", ("reload/src/native_magazine_test.cpp",), test=True)
    add("reload.native-animation.x86", "Reload", ("reload/src/native_reload_animation_test.cpp",), test=True)
    portable("reload.pose", "Reload", ("reload/src/reload_pose.cpp", "reload/src/reload_logic.cpp", "reload/src/reload_pose_test.cpp"))
    portable("reload.bootstrap", "Reload IPC", ("reload/src/reload_bootstrap_test.cpp",))
    add("reload.game.x86", "Reload", ("reload/src/reload_game.cpp", "reload/src/reload_game_test.cpp"), test=True,
        flags=("-Wall", "-Wextra", "-Werror", "-DRELOAD_GAME_TEST"), includes=("src",) + mh, hooks=True,
        link=("-Wl,--image-base,0x400000,--disable-dynamicbase", "-lbcrypt"))
    add("reload.visual.x86", "Reload Rendering", ("reload/src/reload_visual.cpp", "reload/src/reload_visual_test.cpp"),
        test=True, includes=mh, hooks=True, link=("-ld3d9", "-lgdi32", "-luser32"), exclusive=True)
    add("reload.runtime.x86", "Reload Integration", ("reload/src/reload_runtime_test.cpp", "reload/src/reload_logic.cpp",
        "reload/src/reload_pose.cpp", "reload/src/reload_visual.cpp", "reload/src/native_magazine.cpp"), test=True, includes=native, hooks=True,
        link=("-lbcrypt", "-ld3d9", "-luser32", "-lgdi32", "-ldsound"), exclusive=True)
    add("integration.ownership.fixture", "", ("interaction/src/ownership_module_fixture.cpp",), link=("-shared",))
    add("integration.ownership.x86", "Integration", ("interaction/src/interaction_runtime.cpp", "interaction/src/interaction_logic.cpp", "hands/src/weapon_grip_editor.cpp",
        "interaction/src/vr_integration_test.cpp", "reload/src/reload_logic.cpp", "reload/src/reload_pose.cpp",
        "reload/src/reload_visual.cpp", "reload/src/native_magazine.cpp"), test=True, includes=native, hooks=True,
        link=("-lbcrypt", "-ld3d9", "-luser32", "-lgdi32", "-ldsound"), needs=("integration.ownership.fixture",),
        copies=(("integration.ownership.fixture", "BloodMoneyHands.dll"),
                ("integration.ownership.fixture", "BloodMoneyReload.dll")), args=("{fixture}",), exclusive=True)
    add("integration.camera-export.x86", "Integration", ("reload/src/camera_export_test.cpp",), test=True,
        includes=("src",), link=("-municode",), needs=("camera.dll",),
        args=("{artifact:camera.dll}",), exclusive=True)

    # Process/loader fixtures get their own directories and run in a serial lane.
    add("launcher.fixture", "", ("src/launcher_module_fixture.cpp",), flags=relaxed, link=("-shared",))
    add("launchers.camera-modules.x86", "Launchers", ("src/launcher_module_test.cpp",), test=True,
        flags=relaxed, includes=sdk, link=("-municode", "vendor/openvr_api.lib", "-lbcrypt", "-ladvapi32"), assets=openvr,
        needs=("launcher.fixture",), copies=(("launcher.fixture", "expected/BloodMoneyHands.dll"),
        ("launcher.fixture", "old/BloodMoneyHands.dll")), args=("{fixture}/expected/BloodMoneyHands.dll",
        "{fixture}/old/BloodMoneyHands.dll"), exclusive=True)
    add("launchers.reload-modules.x86", "Launchers", ("reload/src/reload_launcher_test.cpp",), test=True,
        includes=("src",), link=("-municode", "-lbcrypt", "-ladvapi32"), needs=("launcher.fixture",),
        copies=tuple(("launcher.fixture", p) for p in ("expected/BloodMoneyCamera.dll", "expected/BloodMoneyHands.dll",
            "expected/BloodMoneyReload.dll", "other/BloodMoneyCamera.dll", "other/BloodMoneyHands.dll")),
        args=("{fixture}/expected", "{fixture}/other"), exclusive=True)
    for name, binary, modules in (("camera", "camera.launcher", "Launchers"),
                                  ("reload", "reload.launcher", "Launchers Reload"),
                                  ("relay", "relay.launcher", "Launchers Tracking")):
        add("launchers." + name + "-self", modules, test=True, needs=(binary,), args=("--self-test",), exclusive=True)
    add("tracking.runtime.fixture", "", ("hands/src/hands_relay_runtime_fixture.cpp",), arch="x64", includes=ovr, link=("-shared",))
    add("tracking.relay.x64", "Tracking IPC", ("hands/src/hands_relay_test.cpp",), arch="x64", test=True,
        includes=ovr, link=("-municode",), needs=("tracking.runtime.fixture", "hands.relay"),
        copies=(("tracking.runtime.fixture", "LibOVRRT64_1.dll"),),
        args=("{fixture}/LibOVRRT64_1.dll", "{artifact:hands.relay}", "--pid", "{pid}"), exclusive=True)
    add("tracking.lifecycle.x86", "Tracking IPC", ("hands/src/hands_ipc_test.cpp",), test=True,
        link=("-municode",), needs=("touch.tracking",), args=("{artifact:touch.tracking}",), exclusive=True)
    add("tracking.help", "Tracking", test=True, needs=("touch.tracking",), args=("--help",), exclusive=True)
    add("tracking.invalid-pid", "Tracking", test=True, needs=("touch.tracking",),
        args=("--serve", "0"), expected=64, exclusive=True)
    add("recording.view", "Integration", test=True, verifier="scripts/test_record_vr.py")
    add("render.brightness", "Rendering", test=True, verifier="scripts/test_vr_brightness.py")
    for module in ("interaction", "reload"):
        add(module + ".native-exe", module.capitalize(), test=True, verifier=module + "/verify-native.py",
            requires_game=True)
    return targets
