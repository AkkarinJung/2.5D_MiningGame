# Deepvein: Art & Sprite Guide

Nov 25, 2026 · @Akkarin

## Art direction

Deepvein is a lamp-lit pixel-art cave seen from above at about 58 degrees: a 3D dungeon of blocks and walls, with flat pixel-art characters standing in it. Most of the screen is near-black, so every sprite must read inside a small pool of warm lamp light.

- **Look:** chunky pixel art, sharp edges (point filtering), a small limited palette per object.
- **World:** walls, floor and ore are textured 3D cubes, lit per pixel by the lamp, crystals and flashes, with shadows and fog of war.
- **Characters, monsters, items:** camera-facing billboards (flat sprites that always face the camera), anchored at their feet.
- **Mood:** dark, quiet, a little dangerous; colour comes mainly from ore, crystals, potions and effects.
- **Engine today:** monsters use the Lantern Depths PNG sheet (32x32 cells, see below); other sprites are still 8x8 pixel grids written as text rows in code (SpriteDef); textures are PNG/JPG files loaded with DirectXTex. The plan below moves sprites to PNG atlases drawn by artists.

## Sprite type: what to use for each object

Recommendation: **pixel-art billboards for everything that moves or is picked up, textured 3D cubes for the world, 2D pixel UI for the HUD.** This keeps the 2.5D prototype look, works with the lighting and shadows already built, and is the cheapest to draw for one person.

| Object | Sprite type | Size (px) | Frames | Why |
| --- | --- | --- | --- | --- |
| Player classes (4) | 3D skinned model (GPU skinning), low-poly / flat-shaded | about 1 tile tall, roughly 1–3k triangles | idle, run, attack (Mixamo); per-weapon attacks later | Decided Dec 3, 2026: kept as a 3D model (GPU skinning, animation blending, LOD already built); a low-poly, flat-shaded style keeps it close to the pixel world |
| Monsters (slime, bat, goblin, brute) | Billboard pixel sprite | 16x16 (brute 24x24) | move 2-4, wind-up 2 (brute) | Same pipeline as the player; flat sprites cast silhouette shadows already |
| Items (potion, bomb) | Billboard pixel sprite | 8x8 or 16x16 | 1-2 (bob in code) | Small and glowing, found in the dark |
| Projectiles (bolt, sword wave) | Billboard sprite, drawn unlit | 8x8 / 16x8 | 2-3 | Bright, should glow over darkness |
| Ore blocks (copper, silver, gold) | Textured cube | 16x16 per face | 1 + 3 crack stages | 3D blocks catch the lamp and cast shadows |
| Crystal | 3D crystal mesh or textured cube with glow | 16x16 | 1 | Emissive; a light source and landmark |
| Walls and floor | Tiling cube / floor textures | 16x16 (or 32x32) | 1 + 2-3 variants | Variation hides repetition in large rooms |
| Effects (rings, debris, flashes) | Procedural in code | n/a | n/a | Already done in Juice / Projectiles |
| HUD, cards, menus | 2D pixel UI + bitmap font | 16x16 icons, 9-slice panels | 1 | Replaces the ImGui stand-ins |

**Not recommended:** hand-painted high-resolution sprites (do not match the 16x16 world textures and are expensive to animate), or high-poly realistic player models (they clash with the pixel-art world).

**Decided (Dec 3, 2026): the player stays a 3D model.** Monsters, items and effects stay pixel-art billboards. For the player: a low-poly, flat-shaded character (or a texture per class on one model), and one low-poly weapon mesh per weapon (15) attached to the right-hand bone, so held weapons match the craft menu.

## Technical sprite spec

Every sprite follows these rules so it lines up with the 1-unit tile grid, stays sharp, and lights correctly.

- **Grid:** 16 px per tile (one world unit). Characters 16x16, large monsters 24x24 or 32x32, items 8x8 or 16x16.
- **Anchor:** bottom-centre = the feet. The quad is drawn from y = 0 upward, so empty rows under the feet make a sprite float.
- **Transparency:** fully transparent or fully opaque pixels only (the shader cuts alpha below 0.5). No soft edges or semi-transparent shadows inside the sprite; the engine draws real shadows.
- **Filtering:** point sampling, no mipmaps. Never scale sprites in the editor; scale by whole numbers only.
- **Palette:** 4-8 colours per sprite, one darker outline colour (not pure black) so sprites separate from the dark floor.
- **Facing:** draw facing right; the engine flips for left. Avoid text or asymmetric details that look wrong when flipped.
- **Atlas:** 256x256 PNG per group (characters, monsters, items, tiles), 1 px transparent padding around each frame, frames in rows (one row per animation).
- **Animation timing:** 8-10 fps for walk and idle, 12-15 fps for attacks; timings live in a data table, not in code.
- **Format:** 32-bit PNG (RGBA), sRGB, no colour profile tricks.
- **Emission:** parts that should glow in the dark (eyes, crystals, potion liquid, bolts) go on a separate emission mask frame of the same size (white = glow), so the shader can make only those pixels bright.

## Asset list

Everything the current game draws, and what art each needs. Placeholder = the 8x8 text sprites or textures in the repo today.

| Asset | Size (px) | Frames | Today |
| --- | --- | --- | --- |
| Warrior | low-poly 3D | idle, run, attack, hurt (Mixamo) | 3D model (all classes) |
| Miner | low-poly 3D | idle, run, attack, hurt (Mixamo) | 3D model |
| Mage | low-poly 3D | idle, run, cast, hurt (Mixamo) | 3D model |
| Rogue | low-poly 3D | idle, run, attack, dash, hurt (Mixamo) | 3D model |
| Cave Slime | 32x32 | idle 4, attack 4 | Done: Brine Slime (Lantern Depths) |
| Gloom Bat | 32x32 | idle 4, attack 4 | Done: Gutter Bat |
| Goblin | 32x32 | idle 4, attack 4 | Done: Bellbone |
| Stone Brute | 32x32 | idle 4, attack 4 | Done: Grout Golem |
| Ember Slime / Frost Bat | 32x32 | idle 4, attack 4 | Done: Brine Slime / Gutter Bat recoloured in code at load |
| Gloamleaf Witch (floor 5 boss) | 32x32, 8 facings | idle 6, walk 8, strike 8, hurt 5, die 9, mend 8, thorn 8, starfall 10 | Done: Gloamleaf Witch by watsubara (`asset/Monster/gloamleaf-witch-32x32/sheets/`), her own texture built at load, standing on (16, 29); veil is not used yet |
| Chomp Bomb (forest) | 32x32 | idle 4 x front, side, back | Done: Chom Bombs by chiecola (`asset/Monster/chomp_idle.png`), recoloured mint body and teal-blue leaves at load; its baked-in shadow is dropped. No walk or attack frames (the attack sheet is in the paid pack): the fuse face is made at load by repainting the eyes as "> <" (`Squint`), and the swelling, flashing and blast are drawn in code |
| Red potion | 8x8 | 1 + emission | 8x8 placeholder |
| Dynamite bomb | 8x8 | 2 (fuse spark) | 8x8 placeholder |
| Magic bolt | 8x8 | 2 | 8x8 placeholder |
| Sword wave | 16x8 | 2 | bolt sprite tinted |
| Copper / silver / gold ore | 16x16 per face | 1 + 3 cracks | tinted brick texture |
| Crystal | 16x16 or mesh | 1 + emission | tinted cube |
| Wall | 16x16 | 3 variants | Brick.jpg |
| Floor | 16x16 | 3 variants | block\_field.png |
| Stairs | 16x16 | 1 + emission | gold square |
| HUD icons (HP, potion, skill x4, ore x4) | 16x16 | 1 | ImGui text |
| Card frames (common, rare, epic) | 64x96, 9-slice | 1 | ImGui window |
| Bitmap font (EN + JP) | 8x8 / 12x12 glyphs | n/a | ImGui + Windows font |

## Game UI: the craft menu

Build the craft menu, and every other game screen, from small self-made pixel-art pieces: 9-slice frames, 16x16 icon sprites in one UI atlas, and a bitmap font. Do not paint the menu as one whole image.

| Approach | How it works | What goes wrong for Deepvein | Verdict |
| --- | --- | --- | --- |
| One whole image | Paint the full menu as one PNG and place text on top | The content changes all the time: only the next tier shows, rows turn into Maxed or Bag full, the bag grows from 12 to 20 slots, C5 adds a Weapons group, and Japanese text has different lengths. Every change means repainting, and scaling blurs it | No |
| **9-slice frames + icon sprites (recommended)** | A few small frames stretch by their middle to any size; icons come from one atlas; text from a bitmap font | Needs a small screen-space sprite batch and a 9-slice drawer in code (one later milestone) | **Yes** |
| Code-drawn only | Plain rectangles and lines, no art (what Dear ImGui does now) | Looks like a debug tool, not pixel art | Only as today's stand-in |

**Self-made pixel art, not bought sprites.** Draw the frames and icons yourself in Aseprite at 1x and show them at a whole-number scale: design for 640x360 and draw at 2x on the 1280x720 screen. Keep the frames theme-neutral (stone and wood), so a theme change only swaps the palette.

**UI pieces (one atlas, `asset\sprite\ui.png`, 256x256):**

| Piece | Size at 1x (px) | States | Used for |
| --- | --- | --- | --- |
| Window frame (9-slice) | 24x24, 8 px corners | 1 | The menu window, card pick, prompts, options |
| Inner panel (9-slice) | 16x16, 4 px corners | 1 | Bag column, recipe column, group boxes |
| Button (9-slice) | 24x12, 4 px corners | normal, hover, pressed, disabled | Craft / Need more / Bag full / Maxed |
| Bag slot | 18x18 | empty, filled, hover | Bag grid, HUD bag strip |
| Cost chip (9-slice) | 12x8, 3 px corners | ok (green edge), short (red edge) | have / need under each recipe |
| Drop button | 8x8 | normal, hover | The x on each bag slot |
| Divider | 8x2, tiles sideways | 1 | Between the Gear, Items and Upgrades groups |
| Material icons | 16x16 | 11 | Bag slots, cost chips (the 8x8 world pickups are separate) |
| Gear icons | 16x16 | pickaxe x5, armor x5, lamp x4 | Gear rows, Equipped list |
| Item and upgrade icons | 16x16 | potion, bomb, torch, bag, heart, boots | Item and upgrade rows |
| Weapon icons (C5) | 16x16 | 15 | Weapons group, Equipped list |
| Bitmap font | 8x8 Latin, 12x12 Japanese | 1 | All text |

**Layout at 1x (640x360), the same as the ImGui stand-in today:** a 450x280 window, centred. The left column (125 px) holds the bag grid (4 slots per row, 18 px slots, 4 px gaps) with the Equipped list below it. The right column holds recipe rows 22 px tall: icon, name, a short description, cost chips, and a button on the right edge. The header shows "Craft" and the "Crafted X!" message.

&#91;embedded content: Craft menu layout · frames, sprites, buttons, font\]

Everything that changes (rows, Maxed, Bag full, the bag size, Japanese text) is layout and text over the same few pieces, so nothing needs repainting when the menu grows.

**Colours** match the HUD and the lamp: frames dark brown #2a211c with a lamp-gold edge #e0a83a lit from the top-left; text cream #ebdcc8; short and red #e66a5c; ok and green #bbe07a.

**How it reaches the screen (the pixel-UI milestone):** one `UiBatch` draws screen-space quads from `ui.png` with point sampling: `DrawNineSlice(rect, piece)`, `DrawIcon(id, x, y)` and `DrawText(font, text, x, y)`. The HUD, card pick, prompts and options menu reuse the same atlas and pieces. Until then the ImGui stand-in keeps exactly this layout, so the swap only replaces the drawing calls.

## Game UI: cursor, aim ring and combat markers

The game is aimed with the mouse: attacks, skills, bombs and dashes go toward the point where the cursor meets the floor. The Windows arrow and today's ImGui stand-ins (a gold ring, the skill button) are replaced by pixel art from the same `asset\sprite\ui.png` sheet, drawn with point sampling at 2x like the rest of the UI.

| Piece | Size at 1x (px) | States | Used for |
| --- | --- | --- | --- |
| Crosshair cursor | 16x16, hotspot at the centre | normal, attack (pressed in, brighter for 0.1 s) | The mouse in play, over the game world |
| Pointer cursor | 16x16, hotspot at the top-left tip | normal, pressed | Over menus: craft menu, card pick, prompts, skill button, options |
| Aim ring (floor decal) | 16x16, drawn flat on the floor, 0.6 tiles across | idle, attack flash | The aim point on the floor while mouse aim is active (hidden after 3 s of keyboard-only play) |
| Skill button (9-slice) | 32x16, 4 px corners | ready, cooling (dim), pressed | Bottom-centre weapon-skill button; the cooldown fill grows left to right inside it |
| Skill icons | 16x16 | 15 weapon skills + 4 class skills | Inside the skill button and the HUD class-skill bar |

**Cursor rules.** Hide the Windows cursor only while it is over the game window (answer `WM_SETCURSOR` with no cursor), and draw the sprite last, above everything, at the mouse position. Use the crosshair over the world and the pointer whenever the cursor is over a menu or button (the same test that stops clicks there from attacking). Keep the crosshair thin with a dark outline (#1a1414) and a warm light centre (#ffdc96), so it reads on both the black cave and the bright town grass.

**Aim ring.** A thin broken circle with four short ticks, warm light (#ffdc96) with a dark outline, matching the crosshair. Tint it with the held weapon's element colour (Fire #ff7a3a, Frost #7fe0ff, Shock #fff07a, Venom #9fe05a, Earth #d0a060; no element = the warm light). It is drawn unlit so it stays visible outside the lamp, and hidden on tiles the player can't see, like monsters.

**How it reads in code:** `MouseAim` already gives the floor point and whether mouse aim is active, and `Input` already knows when the cursor is over an ImGui window. The pixel version only swaps what is drawn: `UiBatch::DrawIcon(cursor, mouse position)` for the cursor, and a flat floor quad with the ring sprite (as `Projectiles` draws its rings) in place of the ImGui circle.

## Lighting and readability

The game is lit almost only by the player's lamp (radius 3 tiles, +1 to +3 with crafted lanterns), so sprites must be readable at low light and from 6-12 tiles of camera distance.

- **Value contrast first:** test every sprite in greyscale; the silhouette must read with no colour.
- **Mid-tone base colours:** the lamp multiplies colours, so very dark sprites vanish. Keep the darkest body colour above about 25% brightness.
- **Glow only where it means something:** crystal, potion liquid, eyes of awake monsters, magic. These go in the emission mask and stay visible in shadow (fog of war still hides them when out of sight).
- **Warm lamp, cool world:** the lamp is orange (#ffb866) and ambient is dark purple-blue, so cool-coloured materials (stone, slime purple) look right in shadow, and warm accents pop under the lamp.
- **Outlines:** one-pixel dark outline in a hue, not black, so sprites separate from the black of unexplored tiles.
- **Ore must be readable by shape, not only colour:** copper, silver, gold and crystal differ in vein pattern too, for colour-blind players.
- **Monsters vs floor:** monster colours must not match floor colours; the floor stays low-saturation.

## Theme options

The theme is not decided yet, and may change with the planned mechanic changes. All four options below keep the same engine and sprite rules; only palette, names and props change.

| Theme | Setting and mood | Palette | Ore / resource | Monsters |
| --- | --- | --- | --- | --- |
| Classic deep mine (current) | Abandoned dwarven mine, lantern light, quiet danger | Warm orange lamp, purple-grey stone | Copper, silver, gold, crystal | Slime, bat, goblin, stone brute |
| Fungal caverns | Glowing mushroom forest underground, eerie and alive | Teal and violet bioluminescence, dark green | Spores, amber, glowcaps, star-crystal | Spore slugs, moths, myconid guards |
| Frozen depths | Ice caves under a mountain, cold and still | Pale blue ice, white frost, warm lamp contrast | Frost iron, sapphire, aurora shards | Ice wisps, yetis, frozen miners |
| Lava foundry | Collapsed forge city near magma, hot and loud | Red-orange glow, black basalt, brass | Obsidian, cinnabar, molten gold, fire opal | Ember imps, slag golems, salamanders |

Decide the theme together with the mechanic changes, then update the asset list names and palettes. Placeholder art can stay until then.

## Pipeline

Art is drawn in a pixel editor, exported as PNG atlases into `asset\sprite\`, and listed in a data table that maps each sprite to its atlas frame.

1. **Draw** in Aseprite (recommended) or LibreSprite (free): one file per character or group, one tag per animation.
2. **Name** files and tags in lower case: `class_miner.aseprite`, tags `idle`, `walk`, `attack`, `hurt`.
3. **Export** a sprite sheet PNG (packed by rows, 1 px padding) plus the JSON frame data Aseprite writes.
4. **Engine (to build):** a texture-atlas loader reads the PNG with DirectXTex and the JSON for frame rectangles; `SpriteAtlas` switches from text rows to these frames; an `Animator` plays tags at the table's fps.
5. **Today:** monsters load `asset/Monster/Lantern Depths/dungeon-atlas.png` (Lantern Depths by derozedev, https://derozedev.itch.io/lantern-depths, listed under Monster Art in `asset/text/credits.txt`) (one row per creature, columns 1-4 idle, 5-8 attack, feet at (16, 28) in each 32x32 cell; `kMonsterArt` in `MonsterData.h` picks the row, size in tiles, hover height and recolour). Items and projectiles are still 8x8 text rows (`SpriteDef` in `MonsterData.h` / `Projectiles.cpp`). A new monster from the sheet needs only a `kMonsterArt` row.
6. **Check in game:** F1 panel shows the lamp, fog and shadows; check each sprite in the dark, under the lamp, frozen (cyan tint), poisoned (green tint) and flashing white.

Textures (walls, floor, ore faces) keep the current path: PNG/JPG in `asset\texture\`, loaded once at start.
