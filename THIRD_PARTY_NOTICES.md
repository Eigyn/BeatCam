# Third-party notices

## Camera2

BeatCam ports logic from [CS_BeatSaber_Camera2](https://github.com/kinsi55/CS_BeatSaber_Camera2) by Kinsi55 and contributors.

| Camera2 file | Adopted in BeatCam | What |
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

```
MIT License

Copyright (c) 2021 Kinsi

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
