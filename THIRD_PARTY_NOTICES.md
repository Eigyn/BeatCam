# Third-party notices

## Camera2

BeatCam ports logic from [CS_BeatSaber_Camera2](https://github.com/kinsi55/CS_BeatSaber_Camera2) by Kinsi55 and contributors.

| Camera2 file | Adopted in BeatCam | What |
|---|---|---|
| `Behaviours/Cam.cs` (`Init`, `CameraBehavioursToDestroy`) | `src/SpectatorCamera.cpp` (`Init`) | Cloning the main camera, removing its children and the components that make it follow the HMD, and switching the clone to a mono RenderTexture camera |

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
