# Deepvein: Player Character and Combat Feel

Dec 3, 2026

What was built to make the 3D player a reusable character for every class, and to make attacking and getting hit feel right. For each change: what it does, why it was added, where it lives in the code and how to switch or tune it in F1. The work ran in phases P1–P6; P5b and the fixes after feedback are listed with the phase they belong to.

## Summary

| Phase | What it gave the game | Purpose |
| --- | --- | --- |
| P1: Combat timing | Real attack clips, damage on the impact frame, combo, input buffer | The character visibly causes every hit |
| P2: Impact | Sounds, hit-stop, camera shake and kick, monster hit reactions, sparks, slash arc | Hits feel heavy and readable |
| P3: Getting hit | Monster attack warnings, hurt glow and clip, red screen edges, hurt arrow, ghost HP bar | Damage taken is fair, visible and never confusing |
| P4: Character template | CharacterData table, weapons held in the hand, legs keep running while attacking, smooth turning | One setup for every class; adding a class is data, not code |
| P5: Look | HDR and bloom, tone mapping, toon shading with outline, the player seen through walls | A clear, consistent art look; the player always readable |
| P5b: Ambient | Soft embers and dust, dust in the lamp light, lamp sway, monster death dissolve, FXAA | The cave feels alive; deaths and explosions read better; smooth edges |
| P6: Performance | Instanced debris and particles | Big fights stay fast |

Every effect has an on/off switch, and most have a strength slider, in F1, so the feel can be tuned while playing.

## Why combat felt off before

These were the problems found in the old code. Each phase fixes some of them.

| Problem | Fixed in |
| --- | --- |
| The "attack" animation was the idle clip: the character stood still while enemies took damage | P1 |
| Damage landed on the button press, before any swing | P1 |
| Clips always looped; no one-shot playback or speed control | P1 |
| One slow blend for every transition, so attacks felt mushy | P1 |
| The attack clip replaced the legs, so the feet slid when moving | P4 |
| Facing snapped instantly between directions | P4 |
| Getting hit only made the model blink | P3 |
| Monsters hurt you by touching you, with no warning | P3 |
| Camera shake was jittery and only moved along one diagonal | P2 |
| Hit-stop only on big events | P2 |
| No combat sounds | P2 |
| The weapon was not held in the hand | P4 |

## P1: Combat timing

**Purpose:** the eye must see the cause of every hit. Damage now comes from the swing, at the moment the weapon connects.

| Change | What it does | Where |
| --- | --- | --- |
| Real clips | Attack 1–3, mining swing, throw, hurt and drink clips from Mixamo (asset\\model\\Miner) | CharacterData.h `kMinerClips` |
| One-shot playback and speed | Action clips play once, between a start and end time, at any speed | animationModel, Player::PlayAction |
| Hit on the impact frame | Each clip has a measured hit time (the frame where the hand moves fastest); damage, bolts and mining happen there | Player (`m_HitPending`) |
| Fitted timing | The wind-up is squeezed to 80–160 ms so the game stays responsive; the follow-through fills the rest of the weapon cooldown | Player::StartAttack |
| Combo | Three swings in a row (Attack 1 → 2 → 3); the last does 1.2× damage. The Mage has only two (1 → 2), each slow (1.5× the staff's pace) and each casting her bolt at the hit; her second is the 1.2× finisher (`CharacterDef::comboSwings`) | Player |
| Input buffer | A press up to 150 ms before the cooldown ends is kept, so fast tapping never drops a swing | Player (`m_AttackBuffer`) |
| Mining swing | When only blocks are in reach, the overhead pick swing plays instead of a combat slash | Player |
| Per-clip blends | Smoothstep blends: about 0.05 s into an attack, 0.12–0.15 s between idle and run | CharacterData.h `blendIn` |
| Run speed sync | The run clip plays at the speed the player actually moves, so the feet don't slide | `runClipSpeed` |

## P2: Impact

**Purpose:** a hit should be felt, not only seen. Sound, a short freeze, camera motion and the victim's reaction all land on the same frame.

| Change | What it does | Where | F1 |
| --- | --- | --- | --- |
| Combat sounds | Swing, heavy swing, hit, crit, mine, break, hurt, kill and cast sounds (asset\\Audio\\sfx), each with random pitch so repeats don't sound robotic | Sfx | Juice > Sound effects |
| Tiered hit-stop | A short freeze only when a swing connects: 40 ms normal, 80 ms crit or kill, 100 ms combo finisher, 70 ms when hurt | Juice::HitStop | Juice > Hit-stop |
| Trauma shake | Smooth noise shake with a little roll, fading by the second | Camera | Juice > Screen shake |
| Camera kick | A spring push along the direction of the attack | Camera::Kick | Juice > Camera kick |
| Monster hit reaction | The sprite squashes, tilts away from the hit, springs back, and vibrates during hit-stop | Monsters::Draw | — |
| Impact spark | A star flash at the point of impact, in the element or crit colour | Juice::Spark | Juice > Impact sparks |
| Slash arc | A crescent that sweeps through the swing | Juice::Slash | Juice > Slash arc |
| Hit light | A short point light flash at the hit | Lighting::Flash | Juice > Hit lights |
| Number pop | Damage numbers pop in and drift apart so stacked numbers stay readable. Every number has a black comic outline; critical hits are bigger (32 px), bright red, with a thicker outline and a 2x pop | Juice::Number | Juice > Number pop |

## P3: Getting hit

**Purpose:** damage you take must never feel random. You can see an attack coming, and when it lands you know it happened and where it came from.

| Change | What it does | Where | F1 |
| --- | --- | --- | --- |
| Attack telegraphs | Monsters no longer hurt by touch. They crouch and glow red during a wind-up (flickering in the last third), then lunge; only the lunge hurts | Monsters (`kAttack`) | — |
| Fair hurtbox | The player is hit by a circle at 70% of its size, so near misses stay misses | Monsters (`kPlayerHurtRadius`) | — |
| Hurt glow | The model glows red-white for 0.15 s instead of blinking | Player::Draw | Juice > Blink i-frames (old) brings the blink back |
| Hurt clip | A short flinch, which never cancels your own swing | Player::TakeDamage | — |
| Red vignette | The screen edges flash red | Juice | Juice > Hurt vignette |
| Low-HP pulse | Below 30% HP the edges pulse red | Juice | Juice > Low-HP pulse |
| Hurt arrow | A red arc around the player points at whatever hit you. Off by default since Dec 2026 (removed from play); F1 can still turn it on | Juice | Juice > Hurt arrow |
| Ghost HP bar | The lost part of the HP bar stays pale for 0.45 s, then drains, so you can see how much one hit took | Hud.cpp `HpBar` | — |

## P4: Character template

**Purpose:** one data-driven character setup that every class uses. Adding a class, or giving a class its own model, means editing a table, not Player.cpp.

| Change | What it does | Where | F1 |
| --- | --- | --- | --- |
| CharacterData table | One row per class: model, height, clip list, run speed, hand bones, grip points, class colour | CharacterData.h `CharacterTable()` | — |
| Shared skeleton | Every class uses the Mixamo bone names, so any clip plays on any class. The Miner, the Warrior (chibi knight, Great Sword clips; mining and throw borrowed from the Miner) and the Mage (witch girl: her own idle, walk, two slashes, hurt and drink. She has no mining swing, her normal attack mines, and no throw clip: bolts cast on her two swings and a bomb leaves her hand without a clip; `CharacterDef::mineClip`, `throwClip`) have their own models; the Rogue has her own model too (dagger idle, walk, two sword-and-shield slashes and an outward slash, throw, hurt, drink; no mining swing, her normal attack mines). A clip can be marked `thrust` (the Warrior's second attack): its hit area is a narrow line (0.55 rad) 30% longer than the slash, and the crescent and hit tests use that shape (`Player::HitReach`, `HitArc`). Each attack clip's hit time is where the posed sword tip is furthest out in front, and its window runs from the sword cocked back to the sword in guard, so a spammed combo plays each move whole and in order (a hit set too early shows a move's strike at the start of the next swing) | CharacterData.h | — |
| Bone sockets | The game can ask where a bone is after animation (used for the hands) | AnimationModel::GetBoneMatrix | — |
| Held weapons | Each weapon family shows a mesh in the right hand: pickaxe, sword, dagger or staff. Knives and the Rogue's daggers are held in both hands, except by a class with `CharacterDef::dualWield` false (the Rogue holds one knife) | CharacterData.h `WeaponMeshTable()`, Player::DrawWeapons | Character > weapon grip and rotation tuning |
| Texture fix | Weapon OBJs load without the horizontal texture flip the old models needed | ModelRenderer::Load (`FlipU`) | — |
| Leg layer | While you move during an attack, the legs keep running and only the upper body swings | AnimationModel::SetLowerLayer | Character > Leg layer |
| Smooth turning | The player turns toward the move direction at 20 rad/s instead of snapping; attacks still snap to the aim | Player (`m_TurnAngle`) | Character > Smooth turn, Turn speed |

**Adding a class model:** rig it in Mixamo (same bone names), put the FBX in asset\\model\\&lt;Class&gt;, and point that class's row in `CharacterTable()` at it. Clips can be shared or given their own `ClipFile` list.

## P5: Look

**Purpose:** a consistent art look with clear readability. The style chosen after testing is toon bands with a dark outline, no glow; the player can always be found, even behind walls.

| Change | What it does | Where | F1 |
| --- | --- | --- | --- |
| HDR scene | The 3D scene draws into a 16-bit float texture, so the lamp, ore and sparks can go brighter than white | PostFX, renderer | Post FX > Post-processing |
| Bloom | Bright parts glow softly (blurred down and up a chain of smaller textures, the dual Kawase method) | PostFX, bloomDownPS / bloomUpPS | Post FX > Bloom, strength, threshold |
| Tone mapping and grading | Brings the bright scene back to the screen range without harsh clipping; saturation and contrast | postCompositePS | Post FX > Tone map, exposure, saturation, contrast |
| Vignette | Darker screen corners | postCompositePS | Post FX > Vignette |
| Hurt colour split | A short red/blue split at the screen edges when hurt and on explosions | PostFX::Pulse | Post FX > Hurt colour split |
| Toon shading | Light on the player falls into 3 hard bands (cel shading), with a minimum light so it never sinks into black | characterPS (pointLitPS + CHARACTER_SHADING) | Character > Shading |
| Outline | A dark outline around the model and weapon (inverted hull: a slightly fatter copy drawn inside out) | skinnedOutlineVS (body), staticOutlineVS (weapon) | Character > Outline |
| Weapon toon | The held weapon gets the body's toon bands (characterPS) and outline, so it never looks smoothly lit next to the cel-shaded body | Player::DrawWeapons | Character > Weapon toon, Weapon outline |
| Rim light | A class-coloured glow on the model's edges. Off by default (not wanted after testing) | characterPS | Character > Rim |
| Seen behind walls | Where a wall hides the player, the player shows through a checker of pixel holes (dither). A flat class-colour style is the alternative | Player::DrawSilhouette, characterDitherPS, flatColorPS | Character > See player behind walls, style |

The depth buffer now has a stencil part (D24S8) for the behind-walls effect.

## P5b: Ambient effects

**Purpose:** the cave feels alive and lit by a real lamp; explosions and deaths read better.

| Change | What it does | Where | F1 |
| --- | --- | --- | --- |
| Soft particles | Round, soft-edged billboards: glowing embers and fireball flashes (bright enough to bloom) and see-through dust puffs that darken away from the lamp | Juice::Embers, Dust, Glow | Juice > Soft embers / dust |
| Where they appear | Explosions (fireball, embers, smoke), weapon hits (a few embers), kills (dust), block breaks (dust cloud, a flash on rare ore), level-ups (embers), burning monsters (embers) | Juice, Monsters | — |
| Lamp dust | Specks drift and twinkle in the lamp light, brighter near the lamp (off in the town) | Juice (`g_Specks`) | Juice > Lamp dust specks |
| Lamp sway | The lamp follows the player on a spring: it lags when you start running, swings past when you stop and sways a little at rest, so light and shadows move | Player::Update | Juice > Lamp sway |
| Death dissolve | A killed monster's sprite crumbles away pixel by pixel with a glowing edge in its colour, shedding embers | Monsters (`m_Corpses`), monsterDissolvePS | Juice > Death dissolve |
| FXAA | Smooths jagged edges as the last post pass, including the toon outline (it also softens the pixel-art monsters slightly) | PostFX, fxaaPS | Post FX > FXAA |

Floor decals (scorch marks and goo splats) were built and then removed after testing.

## P6: Performance

**Purpose:** keep the frame rate steady in big fights. The look does not change.

| Change | What it does | Where | F1 |
| --- | --- | --- | --- |
| Instancing | All visible debris cubes go out in one draw call (also in every shadow pass), and all motes and lamp specks in two (see-through dust, then the glowing ones), instead of one call each. Up to several hundred calls become 1–3 | instancedVS, Juice (BeginBatch / AddInstance / FlushBatch) | Juice > Performance > Instancing, draw-call counter |

Not built from the P6 list (left for later): colour grading LUTs, SSAO, dual-quaternion skinning. (The 3D character showcase on class select is now built: ClassShowcase.)

## VFX (its own class)

**What:** every textured visual effect lives in one class, `VFX`, with its own F1 section, **VFX**. Juice keeps the game feel and calls VFX from its events:
- Juice: hit-stop, shake, camera kick, numbers, debris, soft motes, its star sparks and the old slash band.
- VFX: the looks.

VFX has four parts, all in the one class.

**World effects** (`VFX.cpp`, moved out of Juice, same look as before):
- Hit impacts (used only when hit sparks are off) and element touches.
- Explosions, mining grit and rock bursts, monster deaths.
- Level-up and heal swirls.
- The old slash band's tip flare and finisher ring.

**Ribbons** (`VFXRibbon.cpp`): the sword trail (off by default; F1 > VFX > Sword > Trail), drawn by one shader, `vfxRibbonPS`; the crescents use the same shader. There is one look per element, each built from one F1 colour:
- **Steel** (no element): a clean blue sheet with a white edge.
- **Fire:** licking fbm flames with a hot line.
- **Frost:** crisp ice facets and twinkling glitter.
- **Shock:** thin crackling arcs that jump every frame.
- **Venom:** slow goo with popping bubbles.
- **Earth:** gritty sand with rock specks.

Each ribbon has a hilt edge and a tip edge. (Bolts and Sword Waves had trails too; they were removed on Dec 3, 2026 as not needed. The bolt sprites and hit sparks are enough.) Points are smoothed with Catmull-Rom and fade by age. The pool holds 48 ribbons with generation-checked handles, so a stale handle does nothing.

**Particles and hit sparks** (`VFXParticles.cpp`): one particle pool, shared with the sword aura. Every player hit on a monster, melee or bolt, gets:
- Spark streaks: a white-hot core that cools into a coloured glow, with gravity and a floor bounce.
- A star, burst and glow flash.
- A light flash.
- All in the element's F1 spark colour.

Then each element adds its own touch:
- **Fire:** flame burst, embers, smoke.
- **Frost:** slow drifting sparks, spinning ice shards, cold mist.
- **Shock:** very fast zigzag sparks with no gravity, lightning arcs.
- **Venom:** heavy droplets that splat on the floor, a toxic vapour.
- **Earth:** dim sparks, tumbling rock chips, a dust cloud.

Crits tint toward the crit colour, get bigger, and add a ring. Juice's star spark and impact sprites step aside when the sparks draw a hit.

**Crowds:** an area attack can hit many monsters in the same update. From the third hit in one update each burst shrinks (1/sqrt of the count, down to 30%), and only the first few hits (4 by default) get a flash and a light, so the particle pool does not fill and the screen does not wash out.


**Sword** (`VFXSword.cpp`):
- **Trail:** a two-edged ribbon that follows the real blade. `Player::GetBlade` gives the hand bone plus the weapon mesh. The trail starts above a minimum tip speed and uses the weapon element's look (or a look forced in F1).
- **Element aura on the blade:**
  - Fire: flames and embers.
  - Frost: mist and ice glints.
  - Shock: arcs and crackle sparks.
  - Venom: drips and vapour.
  - Earth: grit and dust.
  - Steel: a tip twinkle.
  - Every element except steel also gets a glow along the blade and a point light in its colour.
- **Crescent:** a flash on the swing plane when a swing lands. It replaces the old flat slash band.
- **Thrust:** for a stab (`ClipFile::thrust`) the crescent is replaced by `VFX::Thrust`: a spear of light that shoots forward past the reach (a glowing shaft widening into an arrowhead, two thin speed lines beside it, drawn with the ribbon shader in the element's look), plus a flash and sparks flying on from the tip.

**Clock:** ribbons, particles and the sword run on a VFX clock. It holds still in menus, and in hit-stop unless F1 says otherwise. World sprites keep playing through hit-stop, as before.

**How it draws:**
- One dynamic vertex buffer.
- One draw call per texture: see-through first (smoke, dirt, rock chips), then additive.
- Ribbons and crescents add one draw each.

**Why:**
- Effects were spread through Juice. In one class they share textures, one renderer, the ribbon shader and one F1 page.
- Element looks make each weapon read differently at a glance.

**Where:**
- `VFX.h`: the class and its API.
- `VFX.cpp`: textures, clock, renderer, world effects, F1 page.
- `VFXRibbon.cpp`, `VFXParticles.cpp`, `VFXSword.cpp`: the parts above.
- `VFXInternal.h`: shared between the VFX .cpp files only.
- `Juice::MonsterHit`: calls `VFX::Hit`.
- `Player::OnActionHit`: calls `VFX::Swing`.

**F1 > VFX:**
- Master switch, textures, freeze in hit-stop, intensity.
- **World effects:** a toggle per family, and test buttons.
- **Trails (ribbons):**
  - Brightness and scroll speed.
  - A colour per element, each with a Preview button that plays a test swing in that look.
- **Hit sparks:**
  - Melee and bolt toggles, element extras, smoke/mist, light.
  - Amount, glow (HDR), gravity, bounce, flash size.
  - Crit tint and its colour.
  - A spark colour per element, with test and crit-test buttons.
  - Replace old hit spark.
  - Smaller bursts in crowds, and how many hits in one update still flash.
- **Sword:**
  - Look: weapon element or forced.
  - Trail life, start/end along the blade, minimum tip speed, mining trail, replace old slash band.
  - Aura and its amount, aura between swings, blade glow.
  - Crescent size.
  - A test swing per element.

| File | What |
|---|---|
| VFX.h / VFX.cpp | VFX class: textures, clock, quad renderer, world effects, F1 page |
| VFXRibbon.cpp | Ribbons: the sword trail |
| VFXParticles.cpp | Particle pool and the element hit sparks |
| VFXSword.cpp | Sword: blade trail, element aura, crescent |
| VFXInternal.h | Shared by the VFX .cpp files only |
| shader\\vfxRibbonPS | Ribbon shader: steel, fire, frost, shock, venom and earth looks |

## Aimed throws

Bombs (E), the Miner's Dynamite, and the Meteor, Toxic Cloud and Blink weapon skills land at a spot you choose:

- **Hold** the key (E, K / Shift / right click, or Z / middle click). A faint white ring around the player shows how far you can throw. A pulsing disc in the skill's colour sits at the cursor at the size of the blast (Blink: the player's size, where you would land), joined to you by a dotted line.
- **Release** to throw there. The spot is clamped to the reach and pulled back before the first wall, so the circle always shows the real landing spot.
- With the keyboard (no mouse use for 3 s) the circle sits on the auto-aim spot instead.
- The on-screen skill button casts straight away with auto-aim. Opening a menu or dying cancels the throw.
- F1 > Mouse: "Hold to aim throws" (off: thrown the moment you press) and "Show throw range" (the circles). Hold to aim is also in Options and saved.

| Throw | Reach (mouse) | Keyboard distance | Radius |
| --- | --- | --- | --- |
| Bomb | 4.5 | 3.4 | 1.5 x Big Bomb |
| Dynamite | 4.5 | 3.4 | 1.9 x Big Bomb |
| Meteor | 6 | 4 | 2 |
| Toxic Cloud | 5 | 3 | 1.7 |
| Blink | 3.2 | 3.2 | - |

## Fixes along the way

| Fix | Cause | Where |
| --- | --- | --- |
| Weapon textures scrambled | The model loader flips textures horizontally; the new weapon OBJs did not need it | modelRenderer (`FlipU`) |
| Shaders failed to build (fxc X4000 "potentially uninitialized") | Early returns in helper functions; rewritten with one return each | pointLitPS, postCompositePS |
| Z weapon skill sometimes did nothing | The press was read after the hit-stop pause check, so a press during any short freeze (every hit, kill or hurt) was lost, and the skill button vanished for those frames. Presses are now kept 0.2 s and used as soon as the freeze or cooldown ends; menus still block them | WeaponSkills::Update, GameState.h `MenuOpen()` |
| Class skill and attack taps lost the same way | Same cause; same fix | Player::Update (`m_SkillBuffer`) |
| Sword trail and drawn blade could drift apart after tuning | `GetBlade` copied the weapon matrix chain from `DrawWeapons` | Player (`WeaponMatrix`, shared) |
| Memory leak on every scene change | `GameObject` had no virtual destructor, so derived members were never destroyed | GameObject.h |
| Dropped items flew straight back into the bag | They were released at 1.1 tiles, inside the 1.7-tile magnet | Pickups (`dropAwayMargin`: walk out past the magnet first) |
| Purple slime splatted green (red bat splatted purple) | Hard-coded splat colours | Monsters (`GooColor` uses `kMonsterArt::goo`, the body colour of each monster's art) |
| Bombs and Dynamite could land on the far side of a thin wall | The arc only checked the tile under the bomb each frame, so it could hop a one-tile wall | TileMap::StopAtWall, used by Player::ThrowTarget |

## Frame order now

1. `Renderer::Begin` (binds the HDR scene texture when post-processing is on)
2. Lights upload, then shadow passes (lamp cube, moon if on)
3. Scene layers 0–3 (TileMap, Player with outline, Monsters, Juice...)
4. `Player::DrawSilhouette`: the player where walls hide it
5. `PostFX::Apply`: bloom, tone map, grading, vignette, colour split, FXAA, onto the back buffer
6. Layer 4 (2D, fades) and ImGui (HUD, menus, F1)

## New files

| File | Job |
| --- | --- |
| CharacterData.h | Clip list, weapon meshes, class character rows, character settings |
| Sfx.h / Sfx.cpp | Pooled one-shot sounds with pitch variation |
| PostFX.h / PostFX.cpp | HDR target, bloom chain, composite, FXAA |
| shader\\post.hlsl, character.hlsl | Shared shader code (excluded from the build, like common.hlsl) |
| shader\\postVS, bloomDownPS, bloomUpPS, postCompositePS, fxaaPS | Post-processing passes |
| shader\\characterPS, characterDitherPS, flatColorPS, skinnedOutlineVS, staticOutlineVS | Player shading, behind-walls effect, outline |
| shader\\monsterDissolvePS | Death dissolve |
| shader\\instancedVS | Instanced debris and motes |
