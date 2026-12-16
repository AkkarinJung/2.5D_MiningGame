# Deepvein: Development Guide v2

Nov 25, 2026 · @Akkarin

## Status

The full prototype game (M0-M6) and the lighting and shadow milestones (M7-M8) run natively in DirectX 11, plus lamp shadows, fog of war and game juice. M9-M11 and the pixel-art UI remain. P0 cleanup is also done: Release shader settings, template leftovers (Score, Result, Enemy, BestFloor) removed, G hotkey removed. The Crafting Update is complete (C0–C9: bag and pickups, ore drops, crafting, combat levels, weapons, elements, weapon skills, the town floor, the options menu), plus smooth high-frame-rate drawing, resolution and window modes, mouse aim and frustum culling. The player character and combat feel work (P1–P6) is done: real attack clips with damage on the impact frame, combat sounds, hit-stop and camera kick, telegraphed monster attacks, the character template with held weapons, HDR post-processing with bloom and FXAA, toon shading with an outline, ambient particles and instancing (see `player-character-and-combat.md`). All textured effects now live in their own VFX class (element trails, hit sparks, sword trail). A code cleanup on Dec 3, 2026 removed the remaining template leftovers (Explosion, Particle, Box, Tree, field, Collision, litTexture shaders) and merged duplicated helpers; `code-reference.md` explains every file and function and why it is built that way. Since then: a town tutorial (Play / Skip every run), Xbox and DualSense controllers, the Treasure Map UI style (parchment panels with torn, burnt edges, brown ink, red bars, a dashed red XP trail and buttons with dashed red borders; it replaced the earlier Comic Noir style), item icons in the bag and craft menu, and a Cards tab in the C menu. This guide replaces the original starter guide as the description of the game as built.

What changed from the original starter guide:

| Topic | Starter guide said | Built instead |
| --- | --- | --- |
| Project base | New CMake project, single main.cpp | The existing GM31 school template (Manager / GameObject / Scene / Renderer), Visual Studio 2026 solution, toolset v145 |
| Language | C++20 | C++14 (template default) |
| Characters | Pixel-art billboards | Monsters are animated 32x32 billboards (Lantern Depths sheet), items 8x8; the player is a 3D Mixamo model (GPU skinning, toon shaded, held weapons) |
| Game UI | Sprite batch + bitmap font | Dear ImGui stand-ins for HUD, class select (four parchment cards: role, stat icons and pips, skill and trait tags, full texts on hover), cards, prompts |
| Text | text\_ja.json / text\_en.json | Code is English; Japanese lines in asset\\text\\ja.txt (English, tab, Japanese) |
| Save | nlohmann/json | Small hand-written JSON reader/writer, safe .tmp writes |
| Map size, darkness | 48x34, LOS darkness | 48x34; real point lights, lamp radius 3, near-black ambient, fog of war |
| Shadows | Moon shadow map only | Lamp cube shadows (main); moon shadows kept but off by default |
| Extras not in the guide | none | Fog of war, game juice, and the Crafting Update (crafting, weapons, elements, town floor) |

## Milestones

&#91;embedded content: Deepvein roadmap · 4 phases, 1 gate\]

Art and UI work waits on the theme and mechanics decision, so nothing gets drawn twice. The 3D player model stays (decided Dec 3, 2026), and its GPU skinning is done.

## How it's built

**Toolchain:** Visual Studio 2026 (platform toolset v145), C++14, Direct3D 11, DirectXTex, Assimp, Dear ImGui 1.92.7. The game runs on the GM31 template: a static `Manager` owns the current `Scene`, a scene holds `GameObject`s in draw layers, and `Renderer` is a static wrapper around the device and context. Game logic updates at a fixed 60 Hz; drawing runs as often as the frame limit allows and blends positions and animation between the last two updates (FrameRate.h, Blend.h). The game draws at the window's size: windowed at a chosen resolution, or borderless fullscreen (Screen.h). In Visual Studio the files are grouped into folders (System, Scenes, Game, UI, Data, Shaders, Libraries) by the .vcxproj.filters file only; on disk they stay in one folder.

**Modules (one .h/.cpp pair each):**

| Module | Job |
| --- | --- |
| TownDecor | The nature models on floor 0: seeded placement (forest, path, grass, rocks), solid props, cut-out leaves |
| TileMap | Floor generation (town floor 0, dungeon floors), ore and pickaxe gate, mining, torches, baked wall meshes, fog-of-war visibility and fog texture, block wobble |
| Player | Movement, class stats, held weapon, class skill, dashes and blink, cards, gear tiers, bag, lamp (with sway), damage, Earth vein breaks, the 3D model: attack timing, combo, leg layer, turning, weapons, outline, behind-walls silhouette |
| CharacterData.h | The character template: clip list, held weapon meshes, one row per class, character shading settings |
| Monsters / MonsterData.h | Fourteen monster types (the Gloamleaf Witch is the floor 5 boss), AI, telegraphed attacks (wind-up, then a lunge, a shot or a burst), element status effects (burn, chill, freeze, poison, stagger, stun), drops, billboard drawing, hit reactions, death dissolve, HP bars (white outline, bright red fill) |
| Projectiles | Bolts (speed, pierce and burst from the weapon), slash waves, bombs, soft blasts, rings |
| Cards / CardData.h | The 22 level-up cards, deals from kills and the pick screen |
| ClassData.h | The four classes: HP, speed, base attack, class skill, trait |
| WeaponData.h / WeaponSkills | 15 weapons with class locks; the Z weapon skills, shared cooldown and skill button |
| Elements / ElementData.h | Element numbers, weakness multipliers, chain-lightning lines |
| Inventory / Pickups / MaterialData.h | The bag (stacks, fixed slots) and floor loot (pool of 128 billboards) |
| Crafting / CraftData.h | The craft menu (C): gear tiers, weapons, items, upgrades |
| OreData.h | Ore grades, drops and colours |
| Prompts | Stairs, gate, restart and death prompts |
| HUD | ImGui HUD (status panel with stats and weapon as paper tags, bag slots, level and XP trail, skill bar; log notes), class select, card pick |
| Lighting | Point lights (16 nearest, lamp in slot 0), flicker (off by default: it made the toon light bands blink), flashes, fog, town preset |
| ShadowMap | Lamp cube shadows (6 faces) and the moon / sun shadow map |
| Juice | Hit-stop, screen shake and kick, damage numbers (element colours, black outline; crits big and red), debris, sparks, slash arcs, soft embers and dust, lamp dust, hurt vignette and arrow, level-up burst; instanced drawing |
| VFX | Textured effects: impacts, explosions, mining bursts, element hit sparks, the sword trail, aura and crescents (one ribbon shader, one particle pool, its own F1 page) |
| Sfx | Combat sounds: pooled one-shots with random pitch |
| PostFX | HDR scene texture, bloom, tone mapping, grading, vignette, hurt colour split, FXAA |
| SaveData | records.json and settings.json (language, frame rate, screen) in save\\ in the game's folder (%LOCALAPPDATA%\\Deepvein if the game folder is read-only; old saves there are copied over once) |
| Text | `Tr()` lookup into asset\\text\\ja.txt |
| DebugUI | The F1 tuning panel |
| Util.h | Shared helpers: `SafeRelease`, colour conversion (`Rgb`, `PackRgb`, `Lighten`) |
| GameState.h | Shared flags: paused (card pick, prompt, craft menu, hit-stop), run stats |
| FrameRate / Blend.h | Fixed 60 Hz logic, free-running drawing, frame limit and VSync, blending between updates |
| Screen | Resolution and window mode; the back buffer follows the window |
| MouseAim | Cursor on the floor, mouse-aim / auto-aim switch, aim ring |
| animationModel / MeshSimplify | Model loading, auto scale to a target height, normal fix, animation blending |

**Frame order (Manager::Draw):**

1. `Renderer::Begin`
2. `Lighting::Upload` picks lights and fills buffer b6
3. `ShadowMap::BeginPass`
4. Moon shadow pass, only if moon shadows are on
5. Six lamp cube faces: every object's `DrawShadow`
6. `ShadowMap::EndPass` binds the shadow textures
7. Scene layers 0–3 draw with the point-lit shader (into the HDR texture when post-processing is on)
8. `Player::DrawSilhouette`: the player where walls hide it
9. `PostFX::Apply`: bloom, tone map, grading, FXAA onto the back buffer
10. Layer 4 (2D) and `DebugUI::Draw` (HUD and F1 panel)

Update order matters for lighting: `Lighting::BeginFrame` runs at the start of `Manager::Update`, then objects add their lights, and the player sets the lamp and refreshes fog of war. Manager::Update runs as many fixed 1/60 s steps as real time needs, and each Manager::Draw blends objects between their last two updates. The game UI is built with ImGui during the update, so every drawn frame until the next update shows it.

## Game systems

The numbers below are the current defaults. Most can be changed live in the F1 panel. If the mechanics change, this section is the one to rewrite.

**Floors.** Each floor is a 48x34 tile grid with rock, ore, crystals and a staircase down. Rock hardness and ore value rise with depth. Patches of grass, clover, ferns and mushrooms grow on the open floor and sway as you walk through them. Standing on the stairs opens a prompt: stay and mine, or descend (monsters below hit harder). Each new floor is recorded in the save file. Every run and restart starts on floor 0, a safe daylight field (no monsters, lamp off, sun shadows); its gate leads to floor 1. The field is dressed with the Nature models (TownDecor): a forest all around (running 16 tiles past the map edge, on grass that does too), bushes along the hedges, a stone path from the start to the gate, clumps of grass and clover, pebbles, and bushes and rocks that block the way like walls. Grass and clover bend away when you walk through them and spring back; a light wind keeps them moving.

**Mining.** Hitting a block lowers its HP; mining power is (class mining + pickaxe bonus) × the held weapon's mining multiplier (× 1.5 with an Earth weapon). Ore needs a pickaxe of its tier, otherwise the hit does no damage. Broken ore drops its metal and stone as pickups for crafting; there is no mining XP or mining level. The Motherlode card adds extra ore weight to the next floors.

**Classes.** Four classes in ClassData.h, picked at the start of a run (keys 1-4):

| Class | Starter weapon | Skill (K / Shift / right click) | Perk |
| --- | --- | --- | --- |
| Warrior | Warrior's Sword (wide arc) | Whirlwind, 4 s | Longer invincibility after a hit |
| Miner | Miner's Pickaxe (mining × 1.3) | Dynamite, 5 s | +1 ore from every block |
| Mage | Mage's Staff (bolts) | Frost Nova, 6 s | Ranged attacks |
| Rogue | Rogue's Daggers (fast) | Shadow Dash, 2.5 s | +15% crit chance |

**Cards.** Kills give XP; each level-up gives +2 max HP, pauses the game and deals 3 cards from the 22 in CardData.h (tougher monsters deal rarer cards). `Player::ApplyCard` turns each card id into its effect.

**Weapons and elements.** The held weapon decides attack shape, reach, speed, mining multiplier, element and the Z weapon skill; the class keeps HP, speed, class skill and trait. Each class can craft only its own weapons (15 in WeaponData.h); Equip in the craft menu swaps them. Every hit carries the weapon's element (Fire, Frost, Shock, Venom, Earth): 1.5× on a monster's weak element, 0.4× on its resisted one, plus a status effect. Details: Crafting Update C5–C7.

**Bag and crafting.** Ore and kills drop pickups that are pulled into a 12-slot bag (up to 20 with upgrades). Bag slots show each item's pixel icon (its floor sprite). The C menu pauses the game: the bag and equipped gear on the left, and two tabs on the right. Craft (pickaxe, armor and lamp tiers, weapons, potions, bombs (E), torches (F) and upgrades; each explanation sits under the recipe's name) and Cards (every card you own with its picture, count and effect). Every run starts with the Old Lantern; the Copper Lantern is the first lantern to craft. Details: Crafting Update C1–C3.

**Tutorial.** Every run starts in the town with "Tutorial: Play / Skip" (Play is the default until it was finished once). Play: copper ore and slimes appear in the town and you start with no lantern; a goal panel walks through the controls, moving, fighting for gel, mining copper and crafting the Old Lantern, then the gate takes you to floor 1 with level and cards reset. Options -> Skip tutorial restarts into a fresh town (same class, Level 1, no cards, an empty bag) without asking again. Played or skipped, the dungeon starts with the Old Lantern. Tutorial runs are not recorded.

**Monsters and drops.** Fourteen monster types live in MonsterData.h (Ember Slime, Frost Bat, Rust Beetle and Lockjaw from floor 2, Wick Wisp from 3, Ragbound from 4, the Chomp Bomb, Sporecap and Tangle Spider on forest floors 3 and 4, the Gloamleaf Witch as the floor 5 boss) and draw as animated 32x32 billboards from the Lantern Depths sheet (Slime: Brine Slime, Bat: Gutter Bat, Goblin: Bellbone, Brute: Grout Golem; the Ember Slime and Frost Bat are recoloured at load; the last six use the sheet's other creatures under their own names). The six reuse existing moves: the Rust Beetle (heavy, half the knockback), Sporecap and Tangle Spider walk like the goblin, the Lockjaw hops like a slime, the Wick Wisp and Ragbound float in the bat's zigzag; each winds up first ("!"). Attack variations (`kAttack` in Monsters.cpp): the Rust Beetle's horn rush and the Lockjaw's leaping bite start from 2-2.6 tiles away and lunge 2.4-3.2 tiles; the Wick Wisp shoots one ember orb (6 tiles) and the Ragbound a fan of three ink orbs, both keeping 3.5-4 tiles away; the Tangle Spider shoots a web orb from 2.5-5 tiles and lunges up close; the Sporecap bursts spores 1.3 tiles around itself after a 0.7 s wind-up; the goblin lunges a second time, re-aimed, 30% of the time. The orbs are the witch's hostile bolts in each monster's colour and do its attack. Idle loops; the attack frames follow the wind-up, lunge and recovery; they face the way they move. The Chomp Bomb (forest floors 3 and 4; Chom Bombs by chiecola, recoloured mint and teal at load) walks up to the player, lights a 0.9 s fuse ("!", squeezes its eyes shut into a "> <" face, swells, flashes white and red faster and faster) and explodes: 1.6 tiles, its attack to the player if still inside (step out to dodge), twice that to other monsters, no blocks broken; blowing itself up gives no XP or drops. Killed before the fuse it pops and drops Gel; killed during the fuse it goes off at once. Freezing or stunning it puts the fuse out. Its sheet has only idle frames (front, side, back), picked by the way it walks. Each has a weak and a resisted element. Kills drop crafting materials (no chance above 70%) and a potion 6% of the time; one or two potions also lie on each dungeon floor. Q drinks one and heals 40% of max HP. Monsters on tiles the player can't see aren't drawn.

**The Gloamleaf Witch (floor 5 boss).** *The attack pattern below is a first version and may change; when it does, update this section together with the `kWitch...` numbers at the top of Monsters.cpp and the pattern comment above `Monsters::UpdateWitch`.*

Floors 3, 4 and 5 are forest floors. Floor 5 is the boss arena (`TileMap::GenerateArena`): an oval clearing with six clumps of trees for cover and no ore. You start at the near (bottom) end, the witch waits at the far end, and two potions lie near the start. No other monsters spawn there. The first time she wakes (she sees you, or you hit her from afar), the boss intro plays: everything freezes for 3.2 s while the camera slides over to her and zooms in (your lamp, as a soft white light, and your sight travel with it, so she and the ground around her are lit and out of the fog of war), and a diagonal WARNING banner (hazard tape, "!" signs and her name, from the VFX pattern pack) slides in across the lower part of the screen, below her, holds, then splits, its top half sliding out left and its bottom half right, so she is shown on her own for a moment; then the camera comes back to you and the fight starts. It plays once per visit to the floor. The stairs behind her are a plain floor tile until she dies (`OpenStairs`), then they appear with a flash and "The way down opens." While she is awake, her name and HP show in a bar at the bottom centre of the screen, just above the weapon-skill button (Hud; 40% of the screen wide, at most 480 px). Art: Gloamleaf Witch by watsubara (8 facings, her own texture built from the pack's sheets).

Warnings: every move that hurts draws a red outline on the ground over exactly the area it hits (`Monsters::BuildAttackWarnings`, drawn flat on the floor under the monsters, from the same numbers as the hits; normal monsters' lunges and the brute's charge get square-ended paths, shots a thin lane per orb, the Chomp Bomb's blast and the Sporecap's burst a circle), brightening and pulsing faster as the hit comes. Wildflower mend has none (it does not hurt).

Stats on floor 5: about 410 HP (220 base, floor scaling), 6 damage per hit, weak to Fire, resists Venom, knocked back only 15%. Executioner cannot kill her outright; freeze and stun wear off 3x as fast on her. Killing her gives 60 base XP (a rare card pick) and drops Core 2-3 and Crystal 1-2 (70% each).

How she fights:

| Part | What she does | How to answer it | Numbers (Monsters.cpp) |
| --- | --- | --- | --- |
| Walking | Keeps the player 2.6-5.5 tiles away: closes in when farther, backs off when closer, drifts sideways in between, always watching the player. A hit makes her flinch (hurt clip) without breaking a move. | Stay close to keep her backing off, or use cover against her ranged moves. | `kWitchNear`, `kWitchFar` |
| Choosing a move | When she can see the player and her pause has run out she picks: Wildflower mend if she is under 60% HP and it is ready, else Branch strike if the player is within 1.8 tiles, else Gilded orb (55%) or Starfall (45%). She stands still for the whole move. | Each move aims where the player stood when it started (Starfall: when it is cast), so moving dodges it. Freezing or stunning her cancels the move. | `kWitchCooldown` (1.1-1.6 s; phase 2 0.7-1.1 s), `kWitchThornChance` |
| Branch strike | "!" and a red glow, a slowed staff swing (about 0.5 s), then the staff hits in front of her. A red fan on the ground shows its reach until it hits. | Step out of the red fan during the wind-up. | 6 damage; range `kWitchStrikeRange` 1.8, half-angle `kWitchStrikeArc` 1.0 rad |
| Gilded orb | About 0.3 s of casting, then a big gold magic ball (with a glowing gold trail, like the Mage's Staff bolt) flies in a straight line (6.5 tiles/s, 11 tiles). Walls and ore stop it. While she casts, a red strip on the ground shows each orb's path (to the first tree or ore). | Step out of the red strip(s), or put a tree clump between you. | 6 damage; cast speed 1.1 in `kWitchAction`; `kWitchDartSpeed`, `kWitchDartRange` |
| Starfall | About 0.5 s of casting, then a circle is marked under the player (red outline, plus the falling-star effect) and a star lands on it 1 s later. | Walk out of the red circle. | 9 damage (1.5x); cast speed 1.2 in `kWitchAction`; radius 1.1; `kWitchStarDelay`, `kWitchStarRadius` |
| Wildflower mend | Under 60% HP, at most every 12 s: blossoms rise and after about 0.5 s she heals 10% of her max HP. | Hit her before it finishes ("Interrupted!"): the heal is lost and still goes on cooldown. | `kWitchHealBelow`, `kWitchHeal`, `kWitchHealCool` |
| Phase 2 (under 50% HP) | "!!" and a gold flash. Gilded orb fires a fan of 3 orbs, Starfall drops 3 stars (one on the player, two 1.5-2.5 tiles away), and her pauses get shorter. | Keep moving between casts. | `kWitchEnrage`, `kWitchDartsEnraged`, `kWitchDartSpread`, `kWitchStarsEnraged` |
| Death | Plays her fall (death clip), holds the last pose, then burns away like other monsters. The stairs appear. | | |

**Run end.** At 0 HP the death prompt shows the run; R opens a restart prompt any time (same class or new class). Best depth and totals go to records.json.

**Language.** English is in the code. Pressing the language button in F1 Render switches to Japanese from asset\\text\\ja.txt (UTF-8, one `English<TAB>Japanese` line per string). Missing lines fall back to English.

## Rendering

The cave should feel dark: the player's lamp is the main light, and anything outside it is black or dimly remembered.

**Lights.** `Lighting` collects point lights every frame: the lamp, crystals, stairs, and short flashes from breaks and explosions. The 16 lights nearest the player go into constant buffer b6, and the lamp is always slot 0. Shaders pointLitVS/PS add the lights, emission and distance fog.

| Setting | Default | Note |
| --- | --- | --- |
| Ambient | 0.025, 0.02, 0.035 | Near black |
| Lamp radius | 3.0 tiles | Crafted lanterns add +1 to +3 |
| Lamp intensity | 2.6 | Flicker off by default (F1) |
| Distance fog | 11 to 21 | From the camera |
| Fog of war | On | View radius = lamp radius + viewExtra (0) |
| Seen brightness | 0.2 | Remembered tiles out of sight |
| Moon | Off | Intensity 0.08 when on |

**Shadows.** The lamp casts omnidirectional shadows. Each frame the scene draws depth into the six faces of a 512 px cube map (bias 0.03), and the pixel shader compares against it using the largest axis of the light-to-pixel vector. The old moon directional shadow map (2048 px, PCF) still exists but is off by default, and its pass is skipped while off.

**Fog of war.** TileMap casts line of sight from the player within the view radius and writes a 48x34 R8 texture: black for never seen, `seenBrightness` for remembered, full for visible. Monsters, HP bars and projectiles on hidden tiles are not drawn, so nothing leaks through the dark.

**Shader slots:**

| Slot | Contents |
| --- | --- |
| b6 | Lights (16) and fog settings |
| b7 | Moon shadow matrix and lamp shadow params |
| t1 / s1 | Moon shadow map, comparison sampler |
| t2 | Lamp cube shadow map |
| t3 / s2 | Fog-of-war texture, linear clamp sampler |

**Juice.** Hit-stop pauses updates when a swing connects (40 ms, 80 ms crit or kill, 100 ms combo finisher, 70 ms when hurt). Trauma screen shake and a camera kick, impact sparks, slash arcs, hit lights, floating damage numbers, a pool of 320 debris cubes that cast shadows (size 0.06), soft embers, glow and dust (384), dust specks in the lamp light, fireflies that wander and blink around the player (the brightest light the floor), block wobble, a dust ring on breaks and a level-up burst. Debris and motes are drawn instanced (one draw call per batch). Each effect has a switch and a strength in F1 Juice.

**Post-processing.** The 3D scene draws into a 16-bit float texture. PostFX adds bloom (a 6-level dual Kawase chain), tone mapping (soft or ACES), saturation, contrast, a vignette and a red/blue split when hurt, then FXAA, and puts the result on the screen. If a post shader is missing, the scene draws straight to the back buffer.

**Player shading.** The player uses characterPS: toon lighting in 3 bands with a minimum light, a dark inverted-hull outline (skinnedOutlineVS) and, where walls hide it, a dithered see-through silhouette drawn with the stencil buffer (depth buffer D24S8). A class-coloured rim light exists but is off. Killed monsters crumble away with monsterDissolvePS. The rest of the game is toon shaded too: pointLitPS cuts the lamp, torch and moon light into 3 bands (the ambient stays smooth), and the 3D monsters use characterPS with the player's dark outline. A screen-space ink outline from the depth buffer (PostFX composite) draws dark lines around walls, ore blocks, decor, pickups, sprites and models in the game.

## Controls and F1 panel

In the game, the Options -> Controls tab shows all of these as a table with key caps and controller buttons (Xbox or PlayStation symbols, switchable). Every key hint in the game (tutorial, prompts, crafting, card pick, class select, title) is drawn the same way, as icons for the keyboard or the controller, whichever you used last. The icons are the Input_UI pack in asset/texture/Input_UI (keys with no image of their own use its blank key with the name written on; the shoulder buttons and View/Menu are drawn, as the pack has none). To add a hint in code, call `UiTheme::Hint("[Q]", "pUp", Tr("Potion"))` or `UiTheme::IconButton`; the spec tokens are listed in OptionsMenu.h.

The other icons in the menus and the HUD (items, gear, weapons, skills, classes, cards, stats, options) come from the Deepvein_UI pack in asset/texture/Deepvein_UI, one atlas of 160 icons. Draw one with `UiTheme::GameIcon(draw, "copper", x0, y0, x1, y1)` (or `GameIconText` before a line of text, `IconTag` for a tag with an icon); the ids are the `id` column of its icons.csv, and `UiTheme::GameIconName("Ember Sword")` gives the id for a game name. A card's icon is in `kCardIcon` (CardData.h): change it there when you add a card.

| Key | Action |
| --- | --- |
| W A S D | Move (the player faces the move direction) |
| Mouse | Aim: attacks, skills, bombs and dashes go toward the cursor on the floor (gold ring); the player turns to the cursor while an attack plays. After 3 s without mouse use, aiming falls back to auto-aim at the nearest monster |
| J / Space / left click (hold) | Attack and mine |
| K / Shift / right click | Class skill. The Miner's Dynamite is aimed: hold to see the reach ring and the landing area at the cursor, release to throw |
| Z / middle click | Weapon skill (or click the skill button at the bottom, which uses auto-aim). Meteor, Toxic Cloud and Blink are aimed the same way: hold, then release |
| Q | Drink a potion |
| C | Craft menu with Craft and Cards tabs (pauses; C or Esc closes) |
| E | Throw a bomb from the bag: hold to aim (up to 4.5 tiles, never over a wall), release to throw |
| F | Place a torch from the bag |
| R | Open the restart prompt |
| 1-4 | Pick a class or card; 1 / 2 at the stairs prompt |
| Esc | Close a prompt or the craft menu; when nothing is open, open Options |
| F1 | Debug panel |

Controllers: an Xbox pad (XInput) or a DualSense (USB or Bluetooth) works everywhere; Options -> Input device picks Auto, keyboard only, Xbox or PlayStation. An Xbox pad counts as found once it is used (a button, stick or trigger), so virtual pads made by Steam, DS4Windows or Parsec do not show as a controller. The hints follow the last device used.

The F1 panel is for tuning while playing. Its sections:

- **Player:** class, position, HP, god mode, heal, skill cooldown, +1 potion
- **Level:** level and XP, give 10 XP, force a level-up pick
- **Mining:** pickaxe tier, mining power
- **Floor:** regenerate, next floor, go to floor 0 / 1, sun settings; on dungeon floors the cave grass (on / off, cover, sway, re-place, counts) the dungeon kit's 3D stone floor tiles and wall faces (each on / off), and the small dungeon kit props (off by default for now; barrels, crates, kegs, trunks and candles against the walls; torches, banners, plaques and shelves on the wall faces, from asset/model/Dungeon: on / off, amount, wall torches give light); in the town also the decoration: nature models on / off (off: the old code-made trees), their shadows, instancing, grass sway (strength, radius, wind), density, re-place, and counts of props, visible copies and draw calls
- **Monsters:** spawn by type, kill all, freeze AI, freeze / burn / poison all
- **Elements:** every element number
- **Bag:** add materials, clear, slot count, magnet radius, bag-full test
- **Crafting:** free crafting, armor and lamp tiers, give one of each item
- **Weapons:** equip, give all class weapons, ignore class lock, no / reset weapon-skill cooldown
- **Cards:** add any card, force a level-up pick
- **Juice:** every effect's switch and strength (impact, getting hit, ambient P5b, instancing and draw-call counter)
- **Post FX:** HDR on / off, bloom, tone map, exposure, saturation, contrast, vignette, hurt colour split, FXAA
- **Character:** held weapons and their grip tuning, leg layer, smooth turning, toon bands, rim, minimum light, outline, see player behind walls
- **Lighting:** ambient, lamp, flicker, fog, toon world (bands, edge softness), fog of war, reveal map, test flash
- **Shadows:** lamp shadows first; moon / sun in a sub-section
- **Save:** status, open save folder, reset records
- **Screen:** window mode, resolution (saved)
- **Mouse:** mouse aim on / off, idle time before auto-aim, aim ring, hold to aim throws (off: thrown on the press), show throw range circles
- **Frame rate:** FPS limit, VSync (saved), measured FPS
- **Render:** language button, clear colour
- **Log:** recent game events

## Open decisions

The core loop works, so mechanics and theme can still change. Decide these before building more content, because they change the art list, the cards and the monster table.

**1. Theme: decided (Dec 14, 2026), more themes layered by depth.** The game already has two: the cave (the classic deep mine) and the forest (floors 3-5, with the witch's arena on 5). More will be added on deeper floors; candidates from the Art & Sprite Guide are Fungal caverns, Frozen depths and Lava foundry. Each theme brings its own palette, block textures, light colours (lamp, crystals), decor and, where it fits, monsters (the element system suits this: frozen floors with more Ember Slimes, lava floors with more Frost Bats).

**2. Mechanic changes.** Write each idea as a short note here before coding it. Questions to answer for each:

- What does the player do differently each minute?
- Which existing systems does it touch (mining XP, cards, classes, light radius, fog of war)?
- Does it need new art or UI?
- Can it be tried with the F1 panel first?

Ideas that fit the systems already built:

| Idea | Builds on | Size |
| --- | --- | --- |
| Lamp fuel: the light shrinks over time, ore or pickups refill it (still thinking) | Lamp radius, fog of war | Small |
| Gold and a shop between floors (still thinking) | Ore, stairs prompt, cards | Medium |
| Floor objectives (break N blocks, find a key) to open the stairs (still thinking) | Stairs prompt, blocks left count | Small |
| Placeable torches that leave permanent light (done: crafted torches, C3) | Lighting (16 lights), fog of war | Small |
| Boss floor every 5 floors (started: floor 5 is the Gloamleaf Witch's arena; deeper bosses still thinking) | Monsters, floor generation | Large |

Dropped (Dec 14, 2026): light-fearing monsters.

**3. Keep or replace the 3D player model: decided Dec 3, 2026, keep it.** The player stays a GPU-skinned 3D model; monsters and items stay pixel-art billboards. To sit better with the pixel world, the player should be low-poly and flat-shaded, with one low-poly weapon mesh per weapon attached to the right-hand bone.

## Next steps and known issues

**Next steps, roughly in order:**

1. Done: C9 options menu (Esc) with language, brightness, render quality, shadows, camera distance, shake, damage numbers, UI scale, screen, frame rate and mouse aim.
2. More themes on deeper floors (decided: layered by depth after the cave and the forest; see Open decisions).
3. Done: fog-of-war polish (tiles fade over time, remembered tiles tinted cool blue-grey, clean wall edges, monsters / loot / torches fade in and out). The map came later as a crafted upgrade: the Cave Map (Hud.cpp), from the tiles seen on the floor.
4. Done (Dec 14, 2026): monsters use the Lantern Depths sheet. Its other six creatures (Wick Wisp, Sporecap, Lockjaw, Tangle Spider, Ragbound, Rust Beetle) became monsters of their own on Dec 16, 2026. Next art job: block textures.
5. UI: the ImGui UI stays (Treasure Map style since Dec 2026, replacing Comic Noir); more art assets may be added to it later instead of a full pixel-art rebuild.
6. M9/M10: GPU skinning and weapon meshes on the hand bone are done (character template, P4); each class has its own rigged model (Warrior, Miner, Mage, Rogue).
7. M11: done (combat sounds, bloom). Music per floor still to do.
8. Small juice: done. Block crack stages (3 stages made in code, F1 > Juice > Block cracks) and the card deal animation (the level-up cards slide out one by one).

**Known issues:**

- **CPU skinning:** fixed: the player model is skinned on the GPU (skinnedLitVS, bone palette in b8). F1 → Player can switch back to CPU skinning to compare.
- **UI scale:** fixed: Options → UI scale (75–200%) scales the fonts and the main windows. It is limited to what fits the window (150% at 1280x720, 120% at 1024x768, 200% from 1920x1080), windowed or borderless; Options says so under the slider when it is limited.
- **Not built yet:** music per floor (only sound effects exist; credits.txt still has a [source] placeholder under Music). Not planned: colour grading LUTs, SSAO, a pixel-art UI rebuild. (Built since: the 3D character showcase on class select, ClassShowcase; the card deal animation.)
