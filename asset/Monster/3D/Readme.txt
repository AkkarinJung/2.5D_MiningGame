DUNGEON MONSTERS     /     WALK UPDATE

11 characters, with both Golden and Sprout versions of Chomp.

Import

Open the character's main FBX to get its mesh, skeleton, base color and the Idle, Walk and Attack takes. Your importer may show a Rig| prefix. For one clip per file, use the FBXs in Separate. Each includes the same rig, mesh and embedded texture. The PNG is also provided for manual texture assignment.

Use the new skeleton with the new clips. The walkers now have additional hip or leg controls and Gutter Bat has foot controls. For Chomp, the Chomp folder has the original Golden look and Chomp-Sprout has the green body with blue-green leaves. Keep the variants in different folders because their filenames match.

Walk

Loop the one-second Walk take in place. The game controls forward travel. Clips.csv gives approximate starting speeds for matching each ground stride at the exported size. Scale the speed with the character size and animation playback rate.

Bellbone, Grout Golem, Sporecap and both Chomps alternate their feet and roll through each step. Rust Beetle alternates groups of three legs. Tangle Spider lifts all eight feet in a staggered pattern. Gutter Bat tucks its feet while flying. Keep the bat at its intended flying height.

Lockjaw and Brine Slime keep their hops. Ragbound and Wick Wisp keep their floating motions.

Idle and Attack

Loop Idle and play Attack once. The suggested attack contact time is 0.583 seconds from the first frame. Trigger game events in your engine. Attack returns to the first idle pose. Both Chomps retain their closed-eye expression during the forward bump.

Previews

Monster-Walk.gif and Monster-Attack.gif show the whole set. Each folder also contains individual previews. The attack previews hold the end pose briefly between repeats.
