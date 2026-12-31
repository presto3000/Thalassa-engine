# Thalassa UE Plugin

Drops Thalassa's simulation/networking core into Unreal Engine as a pure
simulation backend: Unreal renders, Thalassa owns state, simulation and
networking.

**Engine: Unreal Engine 5.8.** Location in the Thalassa repo:
`unreal/ThalassaTestProject/ThalassaTest/Plugins/ThalassaPlugin/` (inside the
`ThalassaTest` test project; there is no other copy).

Read in the Thalassa repository:
- `docs/unreal_sandbox.md`: the plugin's layers, the test level (sandbox),
  keys, how to test a new feature, headless runs;
- `docs/milestone4_ue5_integration_design.md`: coordinate/unit conversion,
  why a world subsystem, the command-injection pattern, build steps.

## Status (2026-11-02)

- Compiles with UE 5.8.4: editor and game targets, Win64 Development, zero
  warnings.
- Shipping game target builds without the `ThalassaSandbox` module.
- Runtime verified headless: 8 automation tests (`Automation RunTests
  Thalassa`), all sandbox scenarios in `-game -nullrhi`, the replay demo, two
  net clients against the dedicated server.
- Not verified yet: anything that needs a window (rendering, input, HUD
  layout), the nav debug drawing, the UMG replay widget.

## Build

1. Build the Thalassa libraries with the release preset
   (`cmake --preset windows-release && cmake --build --preset windows-release`
   in a VS 2022 x64 prompt). Rebuild after every change in `libs/`.
2. Build the project (IDE, or `Build.bat ThalassaTestEditor Win64 Development
   -Project=...\ThalassaTest.uproject`).

`ThalassaEngine.Build.cs` finds the repo automatically (first directory above
the plugin with `CMakePresets.json` and `libs/thalassa_core`); set
`THALASSA_REPO_ROOT` if the project lives outside the repo.

## Quick orientation

- `Source/ThalassaEngine/` — links the prebuilt `thalassa_core`/`sim`/`net`/
  `bridge` static libraries and `fmt`, and exposes their headers.
- `Source/ThalassaBridgeUE/` — one folder per domain, mirrored in `Public/`
  and `Private/` (include as `#include "Core/ThalassaSimQueries.h"`):
  - `Core/` shared types, `ThalassaSimQueries` (all read queries, once),
    `IThalassaSimSource`, `LogThalassa`, nav map file loading;
  - `Local/` `UThalassaWorldSubsystem` (local match, recording, time control);
  - `Net/` `UThalassaNetClientSubsystem`, UDP transport, net game mode and
    controller;
  - `Replay/` `UThalassaReplaySubsystem`, viewer / demo game modes, widget;
  - `Presentation/` `UThalassaPresenterComponent`, `AThalassaUnitActor`,
    `AThalassaSkeletalUnitActor` + `UThalassaUnitAnimSet` / `UThalassaUnitAnimInstance`
    (animated heroes, `docs/unit_animation.md`), `AThalassaCameraPawn`;
  - `Framework/` `AThalassaGameModeBase`, `AThalassaPlayerControllerBase`,
    `AThalassaDebugHUD`;
  - `Debug/` `UThalassaNavDebugSubsystem`;
  - `Rts/` the Rts rule set's mode (`docs/rts.md`): `AThalassaRtsGameMode`
    (local 1v1), `AThalassaRtsPlayerController` (StarCraft 2 style input),
    `UThalassaRtsHudWidget`, the command card rules, the placement ghost;
  - `Private/Tests/` Unreal automation tests.
  Details: `docs/unreal_sandbox.md`.
- `Source/ThalassaSandbox/` — the test level: sandbox game mode and
  controller, `UThalassaSandboxScenario` + built-in scenarios,
  `AThalassaRecordedMatchGameMode`, their tests. Developer tooling, not
  built for Shipping; uses only `ThalassaBridgeUE`'s exported API.
- `Source/ThalassaEditorTools/` — editor only: helpers for the test
  project's asset script (`UThalassaEditorScriptingLibrary`: read / write
  any editable property as text, e.g. Niagara settings Python cannot reach).
- Depends on the engine's Niagara plugin (the ping marker in the world).
