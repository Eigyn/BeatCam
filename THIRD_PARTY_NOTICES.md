# Third-party notices

Qamera2's own code is covered by the [Apache License 2.0](LICENSE). The projects below retain their own licenses.

## Camera2

Qamera2 ports logic from [CS_BeatSaber_Camera2](https://github.com/kinsi55/CS_BeatSaber_Camera2) by Kinsi55 and contributors.

| Camera2 file | Adopted in Qamera2 | What |
|---|---|---|
| `Behaviours/Cam.cs` (`Init`, `CameraBehavioursToDestroy`, `UpdateRenderTextureAndView`) | `src/SpectatorCamera.cpp` (`CloneHeadCamera`, `CreateTexture`) | Cloning the main camera, removing its children and the components that make it follow the HMD, switching the clone to a mono RenderTexture camera, and sizing each camera's texture from its view rect |
| `Configuration/CameraSettings.cs`, `Configuration/CameraBoundsConfig.cs`, `Utils/JsonConverters.cs` | `include/CameraConfig.hpp`, `src/CameraConfig.cpp` | Camera JSON fields, defaults and enum/bool handling, and the `min:max` bounds format |
| `UI/SpaghettiUI.cs` (camera template settings) | `src/CameraConfig.cpp` (`CameraStyleJson`) | Starting pose, output framing, and visibility settings for the Side, Back, Third Person, and Avatar styles |
| `Configuration/CameraSettings.cs` (`ApplyLayerBitmask`), `Utils/VisibilityMasks.cs` | `include/CullingMask.hpp` | Game layer numbers and the culling-mask builder |
| `Configuration/SceneSettings.cs`, `Managers/ScenesManager.cs` | `include/Scenes.hpp`, `src/Scenes.cpp` | Scene names and the camera-per-scene selection |
| `Configuration/MovementScript.cs`, `Middlewares/MovementScriptProcessor.cs`, `Utils/Easings.cs` | `include/MovementScript.hpp`, `src/MovementScript.cpp`, `src/SpectatorCamera.cpp` | Movement script format, CameraPlus conversion, keyframe playback and easing |
| `Middlewares/Smoothfollow.cs`, `Middlewares/Follow360.cs`, `Utils/TransformChain.cs` | `src/SpectatorCamera.cpp` (`UpdateView` and helpers) | First-person smoothing and limits, 360 follow, and the order camera offsets are applied in |
| `HarmonyPatches/TransparentWalls.cs` | `src/main.cpp` | Moving wall parts to their own layers for transparent or hidden walls |
| `Utils/GameScenes.cs` (`SongStarted`) | `src/SpectatorCamera.cpp` (`MovePlatformToItsLayer`) | Moving the platform outline to the floor layer |
| `Utils/GameScenes.cs` (`OnActiveSceneChanged`), `Managers/ScenesManager.cs` (`menuSceneNames`) | `src/main.cpp` (`SceneManager_Internal_ActiveSceneChanged`) | Noticing the return to the menu from the active scene change, and the menu scene names |

## Quest modding libraries

The [QPM lockfile](qpm.shared.json) records the versions used to build Qamera2. The headset loads the following components separately from Qamera2's own library.

| Project | Credit | What it does in Qamera2 |
|---|---|---|
| [Scotland2](https://github.com/sc2ad/scotland2) | Sc2ad and contributors | Loads the mod and lets the studio find other loaded mods. |
| [beatsaber-hook](https://github.com/QuestPackageManager/beatsaber-hook) | Sc2ad, zoller27osu, jakibaki, and contributors | Lets Qamera2 respond to game events such as a song starting or the menu opening. |
| [custom-types](https://github.com/QuestPackageManager/Il2CppQuestTypePatching) | Sc2ad and contributors | Registers Qamera2's custom Unity components, including the spectator camera and audio capture. |
| [Quest-BSML](https://github.com/bsq-ports/Quest-BSML) | RedBrumbler and contributors | Provides controls for the settings menu and movement script studio. |
| [paperlog](https://github.com/Fernthedev/paperlog) (`paper2_scotland2`) | Fernthedev and contributors | Records diagnostic messages through `include/logging.hpp`. |

## Code and headers used in the build

| Project | Use in Qamera2 |
|---|---|
| [And64InlineHook](https://github.com/Rprop/And64InlineHook) by Rprop | `src/InlineHook.cpp` compiles the ARM64 implementation supplied with beatsaber-hook into `libqamera2.so`. |
| [RapidJSON](https://github.com/Tencent/rapidjson) by Tencent and Milo Yip | Qamera2 uses the headers supplied with beatsaber-hook to read and write camera settings, scenes, and movement scripts. |
| [{fmt}](https://github.com/fmtlib/fmt) by Victor Zverovich and contributors | Formats diagnostic messages for paperlog, including details about the OpenXR layers in `src/XrCapture.cpp`. |
| [bs-cordl](https://github.com/QuestPackageManager/bs-cordl) and `libil2cpp` | The Beat Saber bindings generated with Fernthedev's [cordl](https://github.com/Fernthedev/cordl) and Unity's IL2CPP headers let C++ code use game and Unity classes. |
| [TinyXML-2](https://github.com/leethomason/tinyxml2) by Lee Thomason | Quest-BSML includes the XML parser's header through MillzyDev's [NDK package](https://github.com/MillzyDev/NDK-tinyxml2). |

## Design references and compatibility

- Metalit's [Qounters++](https://github.com/Metalit/Qounters) inspired the way `src/Studio.cpp` opens a song environment behind the editor and returns to the menu. Qamera2 implements the scene switch independently. The editor layout follows Eigyn's Camera2+ studio.
- `src/Avatar.cpp` follows Eigyn's BetterBSAvatar for PC (MIT): `AvatarCloneSpawner.cs` for copying the game's avatar and giving it the saved look, and `AvatarTrackedPoseDriver.cs` for posing it from the controllers' view anchors.
- `src/PreviewEditor.cpp` (`AddButton`) adapts the side buttons of Eigyn's StandaloneStreamChat (MIT-0), from `ChatPanel::CreateSideButton`.
- When [MetaCore](https://github.com/Metalit/MetaCore) by Metalit is present, the studio calls its cleanup and end-of-map functions on exit so other mods can reset. MetaCore is optional.
- `src/XrCapture.cpp` uses the [Khronos OpenXR specification](https://registry.khronos.org/OpenXR/) for the types and values used to submit the spectator view.

## Tools and documentation

- The [Beat Saber Modding Group's Quest guide](https://bsmg.wiki/modding/quest/intro.html) credits Calum, Raine, Pangwen, Metalit, and Bloodcloak. It features the [Quest mod template](https://github.com/Lauriethefish/quest-mod-template) by Lauriethefish, danrouse, and Bobby Shmurner.
- Qamera2's `mod.template.json` references the [QuestPatcher.QMod schema](https://github.com/Lauriethefish/QuestPatcher.QMod/blob/main/QuestPatcher.QMod/Resources/qmod.schema.json) from Lauriethefish's project.
- The build scripts follow Eigyn's StandaloneStreamChat setup for Beat Saber 1.40.8. They use [QPM](https://github.com/QuestPackageManager/QPM.CLI) for dependencies and packaging, PowerShell, CMake, Ninja, and the Android NDK.

## MIT license notices

The following components share the MIT terms reproduced below. The question marks in the [beatsaber-hook](https://github.com/QuestPackageManager/beatsaber-hook/blob/v6.4.2/LICENSE), [custom-types](https://github.com/QuestPackageManager/Il2CppQuestTypePatching/blob/v0.18.3/LICENSE), and [Scotland2](https://github.com/sc2ad/scotland2/blob/v0.1.7/LICENSE) copyright lines appear in the original notices.

```text
Camera2
Copyright (c) 2021 Kinsi

And64InlineHook
Copyright (c) 2018 Rprop (r_prop@outlook.com)

RapidJSON
Copyright (C) 2015 THL A29 Limited, a Tencent company, and Milo Yip.  All rights reserved.

{fmt} 11.0.2
Copyright (c) 2012 - present, Victor Zverovich
Copyright (c) 2012 - 2016, Victor Zverovich
Copyright (c) 2012 - present, Victor Zverovich and {fmt} contributors
Copyright (c) 2018 - present, Victor Zverovich and fmt contributors
Copyright Paul Dreik 2019

beatsaber-hook 6.4.2
Copyright (c) 2020 Adam ?

custom-types 0.18.3
Copyright (c) 2021 Adam ?

Scotland2 0.1.7
Copyright (c) 2022 Adam ?
```

```
MIT License

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### Additional exception for {fmt} only

```text
--- Optional exception to the license ---

As an exception, if, as a result of your compiling your source code, portions
of this Software are embedded into a machine-executable object form of such
source code, you may redistribute such embedded portions in such object form
without including the above copyright and permission notices.
```
