# Touchline Duel — Windows Desktop Port Guide (Unreal Engine 5)

This guide maps the browser prototype (`public/engine.js`, `src/athlete.js`, `src/view-3d.js`, `public/client.js`) to the native Windows Unreal Engine 5 C++ starter project in `unreal/TouchlineDuel/`.

---

## 1. Prerequisites on This Windows Machine

Currently `C:\Program Files\Epic Games` has the Epic Games Launcher (`Fortnite`), and neither **Unreal Engine 5** nor **Visual Studio 2022 (MSVC)** is installed in the default `Program Files` locations yet.

Install in this order:

1. **Visual Studio 2022 Community** (free):
   - In the Visual Studio Installer, select:
     - **Desktop development with C++**
     - **Game development with C++**
   - Under *Individual Components*, confirm **Windows 10/11 SDK**, **MSVC v143+ x64/x86 build tools**, and **Unreal Engine installer** / **HLSL Tools** (optional).
2. **Unreal Engine 5.8** (or 5.5–5.7) via **Epic Games Launcher → Unreal Engine → Library → + Engine Versions**:
   - Check **Core Components** + **Starter Content** (optional) + **Engine Source** (optional).
   - If you install a version other than `5.8`, right-click `unreal/TouchlineDuel/TouchlineDuel.uproject` in Explorer and choose **Switch Unreal Engine version...**.
3. **Free Motion-Capture & Mannequin Foundation (Recommended for realistic movement)**:
   - Open **Fab** inside Epic Games Launcher and download Epic's free **Game Animation Sample Project (GASP)** (500+ AAA mocap locomotion animations + Motion Matching / `PoseSearch` setup + Physics Control rig).

---

## 2. How the Browser Prototype Maps to UE5

| Browser File | What Was Ported / Rebuilt | UE5 C++ Class (`unreal/TouchlineDuel/Source/TouchlineDuel/`) |
| --- | --- | --- |
| `public/engine.js` (constants, roles, stats) | 105×68 m pitch, 4–4–2 formation, player traits & squad rosters | `Public/TouchlineTypes.h` |
| `public/engine.js` (`advanceBall`, `solveShotLaunch`) | Upgraded from 2D math to **Chaos 3D Rigid Body Physics** + Magnus spin curve, turf drag, CCD | `AFootballBall` (`FootballBall.h/.cpp`) |
| `public/engine.js` (`locomotion`, `dribble`, `action`) + `src/athlete.js` | Upgraded to `UCharacterMovementComponent` momentum, dynamic turn curves, stamina, first-touch buffer, Anim/Motion-Matching state | `AFootballerCharacter` (`FootballerCharacter.h/.cpp`) |
| `public/engine.js` (`teamContext`, `plan`, `findPassTarget`, `bestDefenderForSwitch`) | 4–4–2 pressing/cover structure, channel/overlap runs, lane-risk pass ranking, smart switching, CPU AI | `UTeamTacticalCoordinator` (`TeamTacticalCoordinator.h/.cpp`) |
| `src/view-3d.js` (`matchFrame`, `broadcastCameraPose`, `sidelineCameraPose`) | Shared Broadcast / Sideline / Full-Pitch dynamic camera (works for 1P and 2P couch co-op without splitscreen) | `ABroadcastCameraActor` (`BroadcastCameraActor.h/.cpp`) |
| `public/client.js` (WASD + Gamepad + charge + right stick) | **Enhanced Input** with hold-to-charge kicks, right-stick directional switch/feint, non-repossessing team control | `ATouchlinePlayerController` (`TouchlinePlayerController.h/.cpp`) |
| `public/engine.js` (`step`, `challenge`, `foul`, goals/restarts) | 22-player match orchestration, Play vs CPU & 2P local couch co-op, swept pickups, keeper parries, fouls/cards | `ATouchlineGameMode` (`TouchlineGameMode.h/.cpp`) |

### Coordinate & Unit Conversion

- The web engine uses `10` sim units per metre (`W = 1050`, `H = 680`, Z up).
- Unreal Engine uses **1 cm = 1 unit** (`100 cm = 1 m`), so every browser coordinate multiplies cleanly by `10.0`:
  - Pitch length (`X`): `-5250 cm` to `+5250 cm` (`105 m`)
  - Pitch width (`Y`): `-3400 cm` to `+3400 cm` (`68 m`)
  - Goal opening (`Y × Z`): `±366 cm` (`7.32 m` wide) × `244 cm` (`2.44 m` tall)
  - `TouchlinePitch::SimToWorld()` and `WorldToSim()` handle conversions cleanly.
- Team 0 (**Coral FC**) attacks `+X` (right); Team 1 (**Sky United**) attacks `-X` (left).

---

## 3. First Build & Playtest Steps

1. Right-click `unreal/TouchlineDuel/TouchlineDuel.uproject` → **Generate Visual Studio project files**.
2. Open `unreal/TouchlineDuel/TouchlineDuel.sln` in Visual Studio 2022, set configuration to **Development Editor / Win64**, and build (`Ctrl+Shift+B`).
3. Launch the editor (`F5` or double-click `TouchlineDuel.uproject`).
4. Open an empty basic level (or create `Content/Maps/PitchTest.umap` with a `DirectionalLight`, `SkyAtmosphere`, and `ExponentialHeightFog` — Lumen & Virtual Shadow Maps are pre-enabled in `Config/DefaultEngine.ini`).
5. Ensure **World Settings → GameMode Override** is set to `TouchlineGameMode` (already set as global default in `Config/DefaultEngine.ini`).
6. Press **Play (Alt+P)**:
   - `TouchlineGameMode` spawns a placeholder turf & goal frames automatically if no actor in the level carries the tag `TouchlinePitch`.
   - It spawns 22 footballers in 4–4–2 formation, the Chaos physics ball, and the shared broadcast camera.
   - Controls work immediately out of the box via runtime Enhanced Input bindings (WASD / Arrows + `J` Pass, `K` Shoot, `L` Through, `I` Cross/Lob, `Q` Switch, `E` Tackle, `Space` Slide/Feint, `C` Jockey/Finesse, `Shift` Sprint, `V` Camera; or standard Xbox/PlayStation controller).

### Testing 2-Player Local Couch Co-op

- Splitscreen is disabled (`bUseSplitscreen=False` in `Config/DefaultEngine.ini`), so both local players share `ABroadcastCameraActor`.
- To start a 2-player local match immediately on Play, set `bSpawnSecondLocalPlayer=True` in `Config/DefaultGame.ini` (or call `StartTwoPlayerLocalMatch()` from a UMG menu Blueprint).
- Plug in 2 controllers (or Controller 1 uses keyboard+gamepad and Controller 2 uses a second gamepad).

---

## 4. Next Steps Toward Realistic Graphics & Movement

1. **Swap Placeholder Cylinders for Motion-Matched Athletes**:
   - Migrate the character & Pose Search assets from Epic's **Game Animation Sample Project** into `Content/`.
   - Create `BP_Footballer` (inheriting from `AFootballerCharacter`), assign the Skeletal Mesh and Motion Matching AnimBP. (`BeginPlay()` automatically hides `PlaceholderBodyMesh` once a `SkeletalMesh` is present.)
   - Drive the AnimBP locomotion and montages (`Kick`, `Lob`, `Header`, `StandTackle`, `SlideTackle`, `Feint`, `KeeperDive`, `Block`, `Stumble`) from `AFootballerCharacter`'s `BlueprintReadOnly` properties (`NormalizedSpeed`, `CurrentMotion`, `bHasBall`, `bIsJockeying`, `bIsSprinting`).
   - Add **Foot IK** and **Physics Control** for realistic ball-touch planting and shoulder-to-shoulder contact reactions.
2. **Realistic Stadium, Turf & Ball Physics**:
   - Build a stadium map and tag your pitch floor actor `TouchlinePitch` so `SpawnFallbackPitchIfEmpty()` steps aside.
   - Assign a **Physical Material** to the turf (`Friction ~ 0.45`, `Restitution ~ 0.52`) and to the goalposts (`Restitution ~ 0.72`) and ball (`Restitution ~ 0.65`) for natural bounce and skidding.
   - Add **Niagara** turf/grass blade spray emitters triggered via `ATouchlineGameMode::OnMatchEvent` (`Tackle`, `Kick`), plus cloth-simulated or Chaos-vertex-driven goal nets.
3. **UI & Audio**:
   - Create a UMG HUD widget reading `CoralScore`, `SkyScore`, `RemainingClockSeconds`, `StatusMessage`, and `Stats` (`Coral`/`Sky` possession, shots, passes, tackles, fouls, cards).
   - Port the procedural match sound cues (`public/audio.js`) to **MetaSounds** driven by `OnMatchEvent` (`Whistle`, `Kick`, `Touch`, `Save`, `Tackle`, `Goal`).
4. **Online Multiplayer (Phase 2)**:
   - When ready to restore online play beyond local couch co-op, mark `ATouchlineGameMode` server-only, enable replication (`bReplicates = true`) on `AFootballBall` and `AFootballerCharacter`, and add **Network Prediction / Chaos Network Physics** plus Steam or Epic Online Services (EOS) room codes.
