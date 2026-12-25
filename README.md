# Ready or Not Cheat

A feature-rich cheat/trainer for Ready or Not, built with C++ using ImGui and DirectX 11. This project is designed for educational purposes and single-player use only.

> **⚠️ Disclaimer:** This project is for educational purposes only. Please respect other players and use this responsibly in single-player or private sessions. Do not grief or ruin the experience for others.

---

## Supported Game Version

- Ready or Not **v1.6.1** (Steam build `27084019`, `ReadyOrNotSteam-Win64-Shipping.exe` dated 2026-12-04)
- The SDK in `ReadyOrNot/ReadyOrNot_SDK/SDK` was generated from this build; every offset the cheat uses comes from that generated table

| Symbol | Offset |
| --- | --- |
| `GObjects` | `0x08C63830` |
| `GNames` | `0x08B61F78` |
| `GWorld` | `0x08DD1B48` |
| `AppendString` | `0x00C99BA0` |
| `ProcessEvent` | `0x00E54E80` |
| `ProcessEventIdx` | `0x4D` |

After a game patch, dump the new SDK with [Dumper-7](https://github.com/Encryqed/Dumper-7) and replace the contents of `ReadyOrNot/ReadyOrNot_SDK/SDK`. Nothing else in the project hardcodes version-specific addresses.

### Changes for v1.6.1 (cheat v2.5.0)

- Replaced the bundled SDK with a dump generated from v1.6.1, which restores working ESP, aimbot and weapon features
- ESP, aimbot, silent aim and bulk operations now scan every streaming level, not just `PersistentLevel`; evidence and dropped weapons commonly live in sub-levels
- Traps read `ETrapState`, so disabled traps render grey instead of looking armed
- World lookup prefers the SDK `GWorld` offset and falls back to the game viewport path
- DirectX 12 is supported: the renderer is detected from the swap chain, and the overlay switches to the `imgui_impl_dx12` backend automatically
- The module pins itself and drains in-flight hook calls before unload; an injector-side eject can no longer unmap the image while `Present` or `ProcessEvent` still point into it
- The DX12 backend writes `ReadyOrNot_dx12.log` in the game's working directory and guards init/render with SEH, so a backend fault disables the overlay instead of taking the game down
- Settings persist as `ReadyOrNot_Settings.ini` next to the DLL (text keys, 87 entries, legacy `.bin` migration); the previous binary blobs were read from the process working directory, which is why they appeared to reset

---

## Table of Contents
- [Features](#features)
- [Quick Start](#quick-start)
- [Known Issues](#known-issues)
- [Build Instructions](#build-instructions)
- [Troubleshooting](#troubleshooting)
- [Credits](#credits)
- [License](#license)

---

## Quick Start

### Prerequisites
- Ready or Not game installed
- DirectX 11 or DirectX 12 renderer (detected automatically on injection)
- Game running in **Windowed** or **Borderless** mode (not fullscreen)
- A DLL injector (most standard injectors work)

### Setup Instructions

1. **Configure the game:**
   - Go to Ready or Not game properties
   - Pick DirectX 11 or DirectX 12 in the game's graphics settings; both are supported
   - Ensure the game is NOT running in fullscreen mode

2. **Injection process:**
   - Launch Ready or Not
   - Wait until you reach the main menu screen
   - Use your injector to inject the DLL into `ReadyOrNotSteam-Win64-Shipping.exe`
   - Press `Insert` to open/close the cheat menu
   - Press `End` to disable every hook and close the menu

> **Unloading:** the module pins itself while hooks are live, so an injector-side eject cannot unmap it in the middle of a `Present` call. `End` removes all hooks immediately; the image stays resident until the game exits, and reinjecting the same DLL path in that session is a no-op. Restart the game to load a rebuilt DLL.

---
## Features

### Core Controls
- **Insert Key** - Toggle cheat menu on/off
- **End Key** - Uninject the DLL from the game

### Combat Features
- **Aimbot**
  - Snap lines and visual targeting
  - Line of Sight (LOS) checks
  - Field of View (FOV) adjustments
  - Configurable max/min distance
  - Smoothing for natural appearance
  - Target bone selection
  - Targeting filters (civilians, dead, arrested, etc.)

- **Silent Aim**
  - Configurable hit chance
  - FOV and LOS checks
  - Target bone selection
  - Snap line visualization
  - Advanced targeting options
  - Shoot from reticle

- **TriggerBot**
  - LOS verification
  - Silent aim integration
  - Customizable targeting filters

### Visual Features
- **ESP**
  - Team indicators
  - Bounding boxes
  - Skeleton visualization
  - Trap detection
  - Distance display
  - Customizable bone colors and opacity
  - Line of sight indicators
  - Objective ESP

- **Custom Reticle**
  - Cross or dot styles
  - Adjustable size and color
  - Position customization
  - Optional "show only when throwing" mode

### Weapon Enhancements
- **No Recoil** - Eliminate weapon kickback
- **No Spread** - Perfect bullet accuracy
- **Auto Fire** - Add automatic fire mode to any weapon
- **Fire Rate Control** - Customize weapon firing speed
- **Infinite Ammo** - Unlimited ammunition
- **Infinite Bullet Penetration** - Shoot through any material
- **Infinite Bullet Damage** - Maximum damage output
- **Add Magazine** - Instant magazine addition

### Player Enhancements
- **God Mode** - Invulnerability
- **Speed Cheat** - Enhanced movement speed

### Mission Utilities
- **Auto Win** - Automatically complete missions
- **Unlock All Doors** - Open any locked door instantly
- **Arrest All** - Arrest all civilians or suspects
- **Kill All** - Eliminate all civilians or suspects (for specific scenarios)

### Multiplayer Utilities
- **Player List**
  - Grant God Mode to players
  - Grant Infinite Ammo to players
  - Teleport players to your location
  - Grant Increased Movement Speed

### Configuration
- **Auto Save/Load** - Automatically save and restore settings
- **Manual Save/Load** - Save and load configurations on demand

Settings live in `ReadyOrNot_Settings.ini`, next to the injected DLL, as plain `section.key=value` text. The file is read at injection, written when the menu closes (`Insert`) and every 600 frames, and can be edited by hand. Configs from the older binary format (`*.bin`) are migrated automatically on first start.
- **Show Enabled Options** - Display active features

---
## Known Issues

- **Mission Retry Bug:** Clicking "Try Again" after completing a mission may cause an infinite loading state. Exit to menu instead, then restart the mission.

> **Tip:** If you encounter any of these issues, uninject the DLL (press `End`), restart the game, and reinject.

---

## Build Instructions

This project is written in C++ and requires Visual Studio to build.

### Requirements
- **Visual Studio 2022** (Community Edition or higher) with the `v143` toolset
- **Windows SDK** (latest version)
- **DirectX 11 and DirectX 12 headers** (included in the Windows SDK)
- **ImGui** and **MinHook** (git submodules of this repository)

### Building the Project

1. Clone this repository to your local machine
2. Fetch the dependencies: `git submodule update --init --recursive`
3. Open `ReadyOrNot.sln` in Visual Studio
4. Select the `Release` and `x64` configuration from the dropdown
5. Build the solution (`Ctrl+Shift+B` or Build → Build Solution)
6. The compiled DLL will be located in the `x64/Release` folder

The first build compiles the generated SDK translation units (`Basic.cpp`, `CoreUObject_functions.cpp`, `Engine_functions.cpp`, `ReadyOrNot_functions.cpp`); it takes noticeably longer than later incremental builds.

### Build Notes
- Always build in `Release` mode
- The DLL supports the DirectX 11 and DirectX 12 renderers; the backend is chosen from the swap chain device type
- Injection should occur at or after the main menu screen

---

## Troubleshooting

### Game Crashes on Injection
- Verify the game is running with the DirectX 11 or DirectX 12 renderer
- Verify the game is in Windowed or Borderless mode (not fullscreen)
- Make sure you're injecting at the main menu, not during loading

### Cheat Menu Won't Open
- Press `Insert` key to toggle the menu
- Ensure the DLL was successfully injected (check your injector's logs)
- Try reinjecting the DLL

### DirectX 12 Diagnostics
- The DX12 backend writes `ReadyOrNot_dx12.log` into the game's working directory
- `[DX12] backend ready` means the overlay attached; `init exception` / `render exception` lines report a guarded failure, and render faults disable the overlay instead of crashing the game

### Features Not Working
- Some features may only work in specific game modes
- Verify you're using the latest version of the cheat

### Build Errors
- Ensure you have all required dependencies installed
- Try cleaning the solution and rebuilding (`Build → Clean Solution`, then rebuild)
- Verify your Visual Studio installation includes C++ development tools

---

## Credits

This project uses the following open-source libraries and tools:

- **[ImGui](https://github.com/ocornut/imgui)** - Immediate mode GUI library
- **[MinHook](https://github.com/TsudaKageyu/minhook)** - Minimalistic x86/x64 API hooking library
- **[Dumper-7](https://github.com/Encryqed/Dumper-7)** - Unreal Engine SDK generator

Special thanks to the developers of these libraries for making this project possible.

---
## License

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file for complete details.

---

**Made for educational purposes only. Use responsibly and respectfully.**
