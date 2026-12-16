DUNGEON MONSTERS    /    11 CHARACTER ANIMATION SET

Each character folder contains a combined FBX with three takes. Look for Idle, Walk and Attack. Some importers include the Rig| prefix. If you prefer one take per file, use the three FBXs in Separate. Each of those also contains the mesh, skeleton and embedded base color. Use the matching PNG if the importer needs a texture assigned manually.

Use the skeleton from this release. Additional controls support the new motions, including independent feet on the four two-legged characters. The combined and separate versions of a character share the same rig.

Playback

Idle      Loop the original idle. The bat uses its existing flight loop.
Walk      Loop for movement. The root stays in place so your game can supply travel. Lockjaw and the slime hop. Ragbound, Wick Wisp and Gutter Bat fly or hover.
Attack    Play once. The character winds up, strikes and returns to its idle starting pose. Lunges are internal poses, and the root stays in place.

The intended contact pose is 0.583 seconds from the start of Attack. Use it as a reference for a game event. Events, hit detection, damage and sound are handled by your game. The GIF previews hold the last pose briefly to separate repetitions.

Clips.csv gives the frame rate, duration and suggested contact frame for each character. The FBX files include the matching end pose for loops. The Gutter Bat keeps the original airborne pivot. Place it at your desired flying height.
