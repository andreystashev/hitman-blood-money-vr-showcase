# Status and known limitations

Beta 0.1 (build 0.1.8.181) is a public pre-release. The game, headset, controllers and selected runtime each affect compatibility and performance.

- **Original (WGC)** is experimental. It captures frames from the original D3D9 renderer through Windows Graphics Capture and can fall back to CPU capture.
- DXVK and D3D9On12 can use GPU transfer on compatible devices. Dense levels and transitions can still have frame-time spikes.
- Ledges, elevators, scripted first-person actions, scopes, weapon-specific interactions, mirrors and clothing are still being refined.
- The recording tool defaults to 1080p. The 2160p recording option adds more load and can lower the effective frame rate.

The automated checks exercise game profiles, renderer transport, audio routing, controls and 4K-to-1080p recording. Background capture tests use simulated tracking.

[Controls](CONTROLS.md) · [Troubleshooting](TROUBLESHOOTING.md)
