# BeatCam

Its literally Camera2, but for standalone.

Mod works by hooking `xrEndFrame` from the games OpenXR instance, and then draws its own OpenXR in layers with its own frame lowest (what streaming tools will see), a larger black frame in the middle (so that you cant see it if your game decides to freeze), and finally the normal game at the top which is what you see normally while playing. The black frame and the games frame are both marked hidden from capture by BeatCam so that streaming/recording tools dont see them.

**Created and ported with AI, designed and tested by human.** I didnt want to straight up copy Camera2 entirely because thats lame, allthough you might find some things pretty similar. 

*You have no idea how long it took me to get this mostly bug free...*

## Goodies

The mod itself has most of what Camera2 has (because Camera2 was ported obviously). 

> first person and positionable cameras, scenes, movement scripts, a literal movement script creation studio, in game recording, camera smoothing, a portrait mode for 9:16 streams / recordings, just to name a few...

works for BS game version `1.40.8_7379` only, no other version. 

## Creds

- Camera2 by Kinsi55 (and contributers) | MIT

## Other stuff
- Built with QPM and Android NDK 27
- Mod is MIT licensed. 


