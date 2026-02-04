# Mimicry

**Steam API Proxy DLL with AppID Override & Achievement Unlocker**

![Language](https://img.shields.io/badge/Language-C++17-blue)
![Platform](https://img.shields.io/badge/Platform-Windows_x64-blue)
![License](https://img.shields.io/badge/License-MIT-green)

A powerful Steam API proxy that functions as a "Man-in-the-Middle" between a game and the Steam Client. It forwards API calls to the real Steam library while overriding the AppID to 480 (Spacewar), enabling access to game features, achievements, and DLC without requiring ownership of the target game.

---

## Table of Contents

1. [Features](#features)
2. [Prerequisites](#prerequisites)
3. [Installation](#installation)
4. [Configuration](#configuration)
5. [Achievements System](#achievements-system)
6. [Building from Source](#building-from-source)
7. [Technical Details](#technical-details)
8. [Troubleshooting](#troubleshooting)
9. [Disclaimer](#disclaimer)
10. [Support](#support)

---

## Features

* **AppID Override:** Forces the game to run under AppID 480 (Spacewar) or any custom ID.
* **License Bypass:** Automatically passes checks for subscription ownership, DLC validation, and VAC status.
* **Dual AppID Mode:** Reports a different AppID to the Steam Client (480) versus the Game executable. This is critical for games with anti-tamper protections like Elden Ring or Sekiro.
* **Custom Achievements:** Fully functional achievement system with local storage and notification support (similar to gbe_fork).
* **Lobby Logger:** Intercepts and logs join requests for multiplayer debugging.
* **Audio Feedback:** Supports custom .wav playback upon unlocking achievements.
* **MinHook Integration:** Uses the MinHook library for robust API interception.

## Prerequisites

* Windows 7, 10, or 11 (64-bit)
* Visual C++ Redistributable 2015-2022
* A running Steam Client (logged in)

## Installation

1.  **Download Release:** Get the latest `steam_api64.dll` from the [Releases] page.
2.  **Locate Game Folder:** Navigate to the directory containing the game's executable (`.exe`).
3.  **Backup Original DLL:** Find the existing `steam_api64.dll` and rename it to `steam_api64.dll.original`. This step is mandatory for the wrapper to function.
4.  **Install Wrapper:** Copy the downloaded `steam_api64.dll` into the game folder.
5.  **Create Config:** Create a file named `spacewar_wrapper.ini` in the same directory.

**Directory Structure Example:**

```text
GameDirectory/
├── steam_api64.dll              (Wrapper)
├── steam_api64.dll.original     (Renamed Original File)
├── spacewar_wrapper.ini         (Configuration)
└── steam_settings/
    ├── achievements.json
    └── achievement.wav
```

---

## Configuration

Create `spacewar_wrapper.ini` in the game directory:

```ini
; AppID: The ID sent to the Steam Client (default: 480 for Spacewar)
; RealAppID: The ID the game sees internally. Useful for bypassing anti-tamper.
AppID=480
RealAppID=0
```

**Dual AppID Example (For Games with Protection):**

```ini
; For Sekiro (AppID 814380)
AppID=480
RealAppID=814380
```

In this scenario, the Steam Client launches the game using the free Spacewar license, but the game internally validates against its actual ID (814380), preventing anti-tamper crashes.

---

## Achievements System

The wrapper includes a full achievement system.

**Setup:**

1.  Create a folder named `steam_settings` in the game directory.
2.  Create `achievements.json` inside that folder.
3.  Define your achievements using the following format:

```json
[
  {
    "name": "ACH_WIN_ONE_GAME",
    "displayName": "First Victory",
    "description": "Win your first match.",
    "hidden": false,
    "icon": "achievement_images/win.png",
    "icongray": "achievement_images/win_gray.png"
  }
]
```

*   `name`: Internal identifier used by the game code.
*   `displayName`: Title shown in the notification.
*   `description`: Text shown in the notification.
*   `icon`: Path to the unlocked achievement image (relative to game dir).
*   `icongray`: Path to the locked achievement image.

**Sound Effects:**
Place a file named `achievement.wav` inside `steam_settings/` to play a sound when an achievement is unlocked.

---

## Building from Source

**Requirements:**

* CMake 3.16 or higher
* MinGW-w64 or Visual Studio 2019+

**Steps:**

1.  Clone the repository:
    ```bash
    git clone https://github.com/Dat1305/Mimicry.git
    cd SpacewarWrapper
    ```
2.  Create a build directory:
    ```bash
    mkdir build && cd build
    ```
3.  Generate build files:
    ```bash
    # For MinGW
    cmake .. -G "MinGW Makefiles"

    # For Visual Studio
    cmake .. -G "Visual Studio 16 2019" -A x64
    ```
4.  Compile:
    ```bash
    cmake --build . --config Release
    ```

The output `steam_api64.dll` will be in the `build` directory.

---

## Technical Details

**Architecture:**

The wrapper acts as a proxy DLL. It exports all functions of the legitimate `steam_api64.dll`. When a game calls a function, the wrapper intercepts it, potentially modifies the data (e.g., changing AppID), logs it, and then forwards the call to the original Steam library (`steam_api64.dll.original`).

**Key Hooks:**

| Interface | Function | Description |
| :--- | :--- | :--- |
| ISteamApps | `GetAppID` | Returns the `RealAppID` defined in the INI. |
| ISteamApps | `BIsSubscribedApp` | Always returns `true` to bypass ownership checks. |
| ISteamApps | `BIsDlcInstalled` | Always returns `true` to unlock DLCs. |
| ISteamUser | `BLoggedOn` | Always returns `true`. |

**Logging:**

Debug information is written to `spacewar_wrapper.log` in the game directory. This is useful for verifying that the wrapper is loading correctly.

---

## Troubleshooting

| Problem | Solution |
| :--- | :--- |
| Game crashes on startup | Ensure `steam_api64.dll.original` exists and is the correct version for the game. |
| Achievements not unlocking | Verify `achievements.json` syntax and ensure the `name` field matches the game's internal string exactly. |
| No sound on achievement | Ensure `achievement.wav` is a valid WAV file and located in `steam_settings/`. |
| "Steam must be running" error | Make sure the Steam Client is actually running before starting the game. |

---

## Disclaimer

**This software is provided for educational and research purposes only.** The authors assume no liability for any misuse of this software. Using this tool to bypass game protections may violate the Terms of Service of Steam and/or game publishers. Users are responsible for ensuring compliance with all applicable laws and regulations.

---

## Support

If you find this project helpful and want to support its development, you can buy me a coffee:

[![Buy Me A Coffee](https://img.shields.io/badge/Buy_Me_A_Coffee-FFDD00?style=for-the-badge&logo=buy-me-a-coffee&logoColor=black)](https://buymeacoffee.com/dat1305)

Your support helps keep this project maintained and motivates further development. Thank you!

---

## Credits

*   **MinHook**: The Minimalistic x86/x64 API Hooking Library by Tsuda Kageyu.
*   **gbe_fork**: Inspiration for the achievement notification system.
