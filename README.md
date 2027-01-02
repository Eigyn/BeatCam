# Qamera2

Its literally Camera2, but for standalone.

Mod works by hooking `xrEndFrame` from the games OpenXR instance, and then draws its own OpenXR in layers with its own frame lowest (what streaming tools will see), a larger black frame in the middle (so that you cant see it if your game decides to freeze), and finally the normal game at the top which is what you see normally while playing. The black frame and the games frame are both marked hidden from capture by Qamera2 so that streaming/recording tools dont see them.

**Created and ported with AI (Claude, Codex), but designed and tested in game by me.**

I didnt want to straight up copy Camera2 entirely because thats lame, allthough you might find some things pretty similar.

*You have no idea how long it took me to get this mostly bug free...*

### THIS MOD USED TO BE CALLED BEATCAM. IT IS NOT THE SAME [BEATCAM](https://github.com/RainzDev/BeatCam) BY `RAINZDEV`! Please go check their mod out! This mod works entirely different from theirs, and is also a little older.

## Goodies

The mod itself has most of what Camera2 has (because Camera2 was ported obviously). 

> first person and positionable cameras, scenes, movement scripts, a literal movement script creation studio, in game recording, camera smoothing, a portrait mode for 9:16 streams / recordings, just to name a few...

works for BS game version `1.40.8_7379` only, no other version.

If you want to build, use **Build.cmd**. Youll need **Powershell 7**, **CMake**, **Ninja**, and **QPM**. run `qpm ndk resolve --download` once beforehand in the project folder to setup NDK, and then run `.\build.cmd`. It will build and package the .qmod for you. Install with MBF.

## Creds

- **Kinsi55 and [Camera2](https://github.com/kinsi55/CS_BeatSaber_Camera2) contributors**
- **Sc2ad and contributors** for [Scotland2](https://github.com/sc2ad/scotland2), [beatsaber-hook](https://github.com/QuestPackageManager/beatsaber-hook), and [custom-types](https://github.com/QuestPackageManager/Il2CppQuestTypePatching).
- **RedBrumbler and [Quest-BSML](https://github.com/bsq-ports/Quest-BSML) contributors** for mod UI.
- **Fernthedev and QuestPackageManager contributors** for [paperlog](https://github.com/Fernthedev/paperlog), [bs-cordl](https://github.com/QuestPackageManager/bs-cordl), and [QPM](https://github.com/QuestPackageManager/QPM.CLI).
- **Metalit** for [Qounters++](https://github.com/Metalit/Qounters) scene-switching idea used in movement script studio.
- **Lauriethefish, danrouse, and Bobby Shmurner** for the [Quest mod template](https://github.com/Lauriethefish/quest-mod-template).
- **[SyncVRFN](https://www.youtube.com/@SyncVRFN)** for the mod suggestion.

See [third-party notices](THIRD_PARTY_NOTICES.md) for the Camera2 port details, additional credits, and license notices.

## Other stuff
- Built with QPM and Android NDK 27
- Mod is Apache 2.0 licensed. 


