# Deepvein: Techniques Used

Dec 1, 2026 · @Akkarin

Every technique the DirectX 11 build of Deepvein uses, grouped by area, as of the C0–C8 build plus frame rate, screen and mouse work, and the player character and combat feel work (P1–P6). Each row gives the technique's name and where it lives in the code.

## Rendering

| Technique | Where |
| --- | --- |
| Forward rendering (Direct3D 11) | renderer, Manager::Draw |
| Painter's algorithm: draw layers with back-to-front depth sorting | manager |
| Spherical billboarding (inverse view rotation) | Monsters, Pickups, Projectiles |
| Bottom-pivot sprite quads | Monsters, Pickups |
| Texture atlasing (sprite atlas generated at runtime; the monster atlas rebuilt from the Lantern Depths and Chom Bombs PNGs with recoloured rows (hue bands); frame animation by per-frame quads) | SpriteAtlas, Monsters.cpp, MonsterData.h |
| Point-filtered (nearest-neighbour) texture sampling | SpriteAtlas, Monsters |
| Alpha testing / alpha-to-coverage (cut-out transparency) | cutoutPS (ALPHA_CUTOUT), Renderer::SetATCEnable, TownDecor |
| Flip-model swap chain (FLIP_DISCARD) with tearing support for uncapped windowed VSync off, and fallbacks for older Windows | Renderer::Init, Renderer::End |
| Mipmap generation at load and texture sharing by file name (reference counted) | ModelRenderer::LoadModel |
| Background asset loading on a worker thread (free-threaded D3D11 device, mutex-guarded resource pool) | ModelRenderer::PreloadAsync, TownDecor::PreloadModels |
| Binary asset cache (raw mesh arrays with source size/time validation; pre-mipmapped DDS textures; write-then-rename) | ModelRenderer (ReadMeshCache, WriteMeshCache, LoadTextureCached) |
| Two-sided rendering for foliage cards (no-cull rasterizer state) | TownDecor::Draw |
| Additive blending | Renderer::SetAddBlendEnable |
| Mipmapped texture loading | DirectXTex, TileMap |
| Emissive materials | pointLitPS, Monsters (hit flash, status tints) |
| Per-instance material tinting (status effects, element-coloured bolts) | Monsters, Projectiles |
| Static batching / mesh baking (all walls in one vertex buffer, one draw call) | TileMap::BuildWallMesh |
| Merged skinned mesh: all parts in one vertex/index buffer, one draw for untextured passes, cached per-part state | AnimationModel::CreateGpuSkinning, Draw |
| Hidden surface removal at bake time (interior wall faces culled) | TileMap::FindVisibleWalls |
| Procedural geometry generation (trees, gate, torches) | TileMap (town) |
| Procedural crack stages: random-walk cracks projected onto the rock's surface by ray–triangle intersection (Möller–Trumbore), 3 cumulative stages by damage | TileMap CrackWalker, DrawOreBlock |
| Procedural texture generation (ring texture) | Projectiles |
| Orthographic projection for screen-space quads | Renderer::SetWorldViewProjection2D, Fade |
| Swap-chain resizing (IDXGISwapChain::ResizeBuffers on WM\_SIZE) | Renderer::Resize, Screen |
| Windowed and borderless-fullscreen window modes | Screen |
| Back-face culling (rasterizer CULL\_BACK; off in shadow passes) | renderer, ShadowMap |
| View-frustum culling: bounding sphere vs 6 planes extracted from view × projection (Gribb–Hartmann), for the camera and every shadow camera | Culling (fed by Renderer::SetViewMatrix / SetProjectionMatrix); TileMap, Monsters, Pickups, Projectiles, Juice |
| Occlusion culling (skip objects hidden behind others) — not implemented | fog-of-war visibility culling covers most of this today |
| HDR rendering to a 16-bit float render target | PostFX, Renderer::Begin |
| Bloom: bright-pass with a soft knee, dual Kawase down / up sampling chain (6 levels) | PostFX, bloomDownPS, bloomUpPS |
| Tone mapping (soft shoulder curve, ACES filmic fit), saturation and contrast grading | postCompositePS |
| Vignette and chromatic aberration pulse | postCompositePS, PostFX::Pulse |
| FXAA (fast approximate anti-aliasing, after FXAA 3.11) | fxaaPS |
| Full-screen triangle generated from SV\_VertexID (no vertex buffer) | postVS |
| Toon / cel shading (light quantised into bands with soft edges) | characterPS (pointLitPS + CHARACTER\_SHADING) |
| Inverted-hull outline (normal push, front-face culling) | skinnedOutlineVS, staticOutlineVS, Player::Draw, Player::DrawWeapons |
| Fresnel rim lighting (off by default) | characterPS |
| Stencil-masked occluded silhouette (depth-equal mark, depth-greater draw), screen-door dither transparency | Player::DrawSilhouette, characterDitherPS |
| Dissolve effect: per-texel hash noise threshold with an emissive edge | monsterDissolvePS, Monsters::Draw |
| Soft billboard particles (procedural gaussian sprite; additive embers and glow, alpha-blended dust) | Juice |
| Ambient wandering particles with per-particle blink cycles, wall avoidance and fog-of-war fade; brightest few promoted to point lights | Juice (fireflies) |
| Patch-based procedural scattering on a tile grid (distance falloff from random centres, wall-adjacent variants) | TownDecor::BuildCave |
| Hardware instancing (per-instance world matrix and colour in a second vertex stream, DrawInstanced / DrawIndexedInstanced) | instancedVS, Juice, TownDecor, ModelRenderer::DrawInstanced |
| Per-instance frustum culling before the instance-buffer upload (only visible copies are drawn, per pass) | TownDecor::DrawKindInstanced |
| Shader permutations by preprocessor define (one source, several compiled shaders) | pointLitPS, skinnedLitVS |
| Ribbon trails: point history smoothed with Catmull-Rom splines, two-edged (hilt and tip), faded by age | VFXRibbon (sword trail) |
| Procedural effect shader: value noise and fBm with per-element colour ramps from u (age) and v (across), no textures | vfxRibbonPS |
| CPU-built quad batching into one dynamic vertex buffer (Map WRITE\_DISCARD), one draw call per texture | VFX::Flush, Juice |
| Velocity-aligned spark streaks with a cooling colour ramp (white-hot core, coloured glow) | VFXParticles (KSpark) |

## Lighting and shadows

| Technique | Where |
| --- | --- |
| Per-pixel (Phong-style) point lighting with distance attenuation | pointLitVS / pointLitPS |
| Light culling (nearest-16 selection per frame, lamp pinned to slot 0) | Lighting::Upload |
| Constant-buffer light list (b6) | Lighting, pointLitPS |
| Procedural light flicker (noise-modulated intensity) | Lighting::Flicker |
| Transient dynamic point lights (breaks, explosions, crafting, shatters) | Lighting::Flash |
| Lighting presets per floor (dungeon dark, town daylight) | Lighting::ApplyFloorPreset |
| Omnidirectional shadow mapping (6-face depth cube map around the lamp) | ShadowMap (lamp pass), pointLitPS |
| Cube-map face selection by major axis (light-to-pixel vector) | pointLitPS |
| Directional shadow mapping with an orthographic light camera (moon / sun) | ShadowMap |
| Percentage-closer filtering (PCF) with a comparison sampler | ShadowMap, pointLitPS |
| Depth bias (shadow-acne prevention) | ShadowMap |
| Depth-only rendering with a null pixel shader (shadow passes) | ShadowMap, TileMap::DrawShadow |
| Alpha-tested shadow casters (sprite silhouettes) | shadowAlphaPS, Monsters, Pickups |
| Render-target switching with pipeline-state save / restore | ShadowMap::BeginPass / EndPass |
| Render-pass culling (disabled shadow passes skipped) | ShadowMap, Manager::Draw |
| Linear distance fog (camera-relative) | pointLitPS |
| Fog of war: grid ray-cast visibility baked to an R8 visibility texture, sampled in the pixel shader | TileMap::UpdateVisibility, UploadFog, pointLitPS |
| Explored-area memory with a desaturated cool tint (R8G8 fog texture: brightness + remembered amount) | TileMap, pointLitPS |
| Visibility culling from fog of war (CPU per-object test, a potentially visible set) | Monsters, Pickups, Projectiles, Elements |
| Temporal fog fade (per-tile brightness eased toward its target each update) | TileMap::AnimateFog |
| Wall-edge visibility expansion (walls touching visible floor count as visible) | TileMap::UpdateVisibility |
| Per-object visibility fade (monsters, pickups, torches fade to black in and out of sight) | Monsters, Pickups, TileMap |

## Models and animation

| Technique | Where |
| --- | --- |
| Model import with Assimp (FBX, left-handed conversion, real-time post-processing) | animationModel |
| Skeletal animation (bone hierarchy, keyframe channels) | animationModel |
| GPU skinning: linear blend skinning in the vertex shader (bone palette of up to 128 matrices in b8, 4 bone indices and weights per vertex, static vertex buffers); CPU skinning kept as a fallback | animationModel |
| Keyframe interpolation (vector lerp, quaternion slerp) | animationModel |
| Animation cross-fading (pose blending between two clips) | animationModel, Player::SetAnimation |
| Sub-frame animation sampling (interpolated playback between updates) | animationModel, Player::Draw |
| Bounds-based model normalization (scale to a target height, feet at y = 0) | AnimationModel::SetTargetHeight |
| Normal orientation repair (normals vs triangle winding, flip if inverted) | animationModel (load) |
| Bone lookup caching and bone-palette indexing (resolved once at load) | animationModel |
| Texture atlas built at load on the GPU: a model's part textures packed on shelves with 2-texel edge borders (CopySubresourceRegion, no decoding), UVs remapped and part colours baked into vertex colours, so all of a model's textured parts draw in one call (the Warrior: 50 calls -> 1) | AnimationModel::BuildAtlas, CreateGpuSkinning, Draw |
| One-shot clips with start / end trims, playback speed and animation events (impact frame) | animationModel, Player, CharacterData.h |
| Smoothstep cross-fades with per-clip blend times | Player::SetAnimation, CharacterData.h |
| Animation layering: lower-body override by bone subtree mask (legs run under upper-body attacks) | AnimationModel::SetLowerLayer |
| Bone sockets / attachment points (held weapons on the hand bones) | AnimationModel::GetBoneMatrix, Player::DrawWeapons |
| Locomotion speed matching (run clip rate follows movement speed) | Player, CharacterData.h |
| Data-driven character template (shared skeleton, clip and weapon tables per class) | CharacterData.h |
| Angular smoothing of facing (rate-limited turn, snap on attack) | Player |
| 3D character showcase on the class select: screen-fitted camera (feet line and columns mapped from the UI layout through the projection), hover-driven clip blending, rim glow easing, mouse picking by column | ClassShowcase, ClassSelect |
| Mesh simplification: edge collapse with quadric error metrics (Garland & Heckbert) | MeshSimplify |
| Seam, border, flip and skin-weight protection during simplification | MeshSimplify |
| Progressive meshes / LOD (collapse sequence recorded once, any level replayed) | MeshSimplify, AnimationModel::SetDetail |

## World generation

| Technique | Where |
| --- | --- |
| Seeded procedural content generation (deterministic RNG per floor) | TileMap::Generate |
| Tile-based grid world representation (48x34) | TileMap |
| Random obstacle placement (pillars, broken wall runs) | TileMap::Generate |
| BFS distance field (Dijkstra map) from the start tile | TileMap::ComputeDistances |
| Connectivity analysis with flood fill (unreachable areas sealed) | TileMap::Generate |
| Exit placement at the farthest reachable tile (max BFS distance) | TileMap::Generate |
| Clustered resource placement with depth-weighted rarity | TileMap::PlaceOre |
| Guaranteed early resources (first veins are copper) | TileMap::PlaceOre |
| Hand-authored hub level (town, floor 0) | TileMap::GenerateTown |
| Seeded prop scattering: jittered grid (forest), rejection sampling with spacing and keep-clear zones (field props), clustered placement (grass clumps) | TownDecor::Build |
| Interactive foliage: per-instance damped springs bent away from the player, applied as a shear in the instance world matrix (base fixed, length kept), plus phase-shifted wind | TownDecor::Update, TownDecor::PropWorld |
| World extended past the playable map (floor quad and scattered forest) so the camera never sees the edge | TileMap (kTownMargin), TownDecor::Build |
| Height-aware placement for a fixed camera (props near the camera kept low so they never hide the play area) | TownDecor::Build |
| Solid-prop occupancy grid layered over the tile map | TileMap::Blocks, m_PropSolid |
| 4-connected flood fill with timed propagation (Earth vein breaks) | Player::QueueVein |

## Gameplay, AI and physics

| Technique | Where |
| --- | --- |
| Flow-field pathfinding (shared BFS integration field from the player) | Monsters::BuildFlow, Steer |
| Dirty-flag recomputation of the flow field (player tile or map changed) | Monsters::Update |
| Seek steering with a line-of-sight shortcut | Monsters::Steer |
| Grid ray marching for line of sight (half-tile steps) | Monsters, TileMap::CanSee |
| AI activation by perception radius (sleep / wake) | Monsters::UpdateOne |
| Finite state machine (brute: walk, wind-up, charge, rest) | Monsters::UpdateBrute |
| Behaviour-specific locomotion (impulse hops, sinusoidal zigzag) | Monsters::UpdateOne |
| Separation steering (pairwise overlap resolution) | Monsters::Update |
| AABB vs tile-grid collision with axis-separated resolution (move and slide) | TileMap::MoveAndSlide |
| Bounding-circle intersection tests (circle vs circle) | Monsters (contact, bolts) |
| Sector (cone) intersection tests for melee swings | Monsters::HitInArc, TileMap::BlocksInArc |
| Radius overlap queries for area-of-effect damage | Monsters::HitInRadius |
| Continuous collision by sub-stepping (anti-tunnelling) | Projectiles::Update |
| Hit de-duplication by hit id (dash, wave, piercing bolt) | Monsters::HitOnce, HitPierce |
| Impulse knockback with exponential damping | Monsters |
| Parametric ballistic arc (lerped position, sine height) | Projectiles (bombs) |
| Euler-integrated particle physics with restitution and attraction (pickups) | Pickups |
| Timer-based status effect system (DoT, stacking slow, crowd control) | Monsters::UpdateOne, ApplyElement |
| Elemental damage matrix (weakness / resistance multipliers) | Elements::Multiplier, MonsterData.h |
| Greedy nearest-neighbour chain targeting (shock) | Monsters::ApplyElement (shock) |
| Cascading on-death effects (burn spread, frozen shatter) | Monsters::OnDeathEffects |
| Timed event queue / scheduler (staggered blasts, quake breaks, cloud ticks) | WeaponSkills::UpdateEvents |
| Global (shared) cooldown across weapons | WeaponSkills |
| Dash with i-frames (invincibility frames) | Player::StartDash |
| Attack state machine: wind-up, active (hit) frame, recovery, combo chain | Player::StartAttack, UpdateAttack |
| Input buffering (presses kept through cooldowns and hit-stop) | Player, WeaponSkills |
| Telegraphed enemy attacks (wind-up, lunge, recover) and a reduced player hurtbox | Monsters |
| Swept teleport with step-wise collision probe (Blink) | Player::Blink |
| Target acquisition / aim assist (nearest visible enemy) | Player::AimAngle, Monsters::FindTarget |
| Critical-hit roll (Bernoulli trial, 2x damage) | Player::RollDamage |
| Weighted random selection / roulette wheel (card rarity, spawn pools) | Cards, Monsters::RandomType |
| Loot tables with independent rolls and a probability cap (70%) | Monsters::Damage, MonsterData.h |
| Reservoir sampling (pick a spawn tile without building a list) | Monsters::Update |
| Linear experience curve with queued level-ups | MonsterData.h, Player::GainXp |
| Slot-based inventory with stack limits | Inventory |
| Transactional crafting checks (simulate payment on a copy, then commit) | Inventory, Crafting |

## Engine and architecture

| Technique | Where |
| --- | --- |
| Fixed-timestep game loop with an accumulator (60 Hz) | main.cpp |
| Render-state interpolation (decoupled update and render rates) | GameObject::BeginInterpolate, Blend.h |
| Interpolation snapping on teleports | GameObject, Blend.h, Player::Blink |
| Frame-rate limiting and VSync (Present sync interval) | FrameRate, main.cpp, Renderer::End |
| High-resolution timing (QueryPerformanceCounter, 1 ms timer) | main.cpp |
| Scene / GameObject / Component architecture | GM31 template: manager, Scene, GameObject |
| Service-locator lookup of game objects by type | Manager::GetGameObj |
| Static facade over the D3D11 device and context | renderer |
| Global game-state flags for pausing (card pick, prompt, craft menu, hit-stop) | GameState.h |
| Data-driven design: tables in \*Data.h headers | ClassData.h, WeaponData.h, MonsterData.h, CraftData.h and others |
| Object pools with fixed capacity (pickups, debris, lightning lines, VFX sprites, particles and ribbons) | Pickups, Juice, Elements, VFX |
| Generational handles (index + generation, so a stale handle is harmless) | VFX ribbons |
| Effect level of detail under load (smaller bursts and fewer lights when many hits land at once) | VFX::Hit |
| Virtual destructors on polymorphic bases (objects deleted through base pointers) | GameObject, Scene, Component |
| Unordered O(1) removal (swap-and-pop) | Monsters, Projectiles, Player, WeaponSkills |
| Deferred command execution between update and render (resolution change) | Screen::RequestApply |
| Atomic file writes (write-temp-then-rename; corrupt files kept as .bak) | SaveData |
| Minimal hand-written JSON serialization | SaveData |
| String-table localization (English key, Japanese value) | Text::Tr, asset\\text\\ja.txt |
| D3D11 debug layer leak detection (ReportLiveDeviceObjects) | renderer (Debug builds) |
| Logical project grouping (MSBuild filters, files unmoved on disk) | GM31\_Game.vcxproj.filters |

## Input, UI and feedback

| Technique | Where |
| --- | --- |
| Input polling with edge detection (held / pressed this frame) | Input |
| Screen-to-world ray casting (unprojection + ray–plane intersection) | MouseAim::Update |
| Input-mode detection with idle timeout (mouse aim vs aim assist) | MouseAim::Active |
| UI input capture / event consumption (ImGui WantCaptureMouse) | Input, DebugUI::WantsMouse |
| Immediate-mode GUI (Dear ImGui) for HUD, menus, prompts, F1 panel | Hud, Crafting, Cards, Prompts, DebugUI |
| GPU queries: pipeline statistics (vertices, triangles, shader runs) and timestamps (GPU ms), read back without stalling | GpuStats (F1 -> GPU stats) |
| Wireframe triangle view (rasterizer state FillMode = WIREFRAME, F2) | Renderer::BeginScenePass, Raster; GpuStats |
| World-to-screen projection (clip space to viewport) for labels and markers | Hud, Juice, Elements, MouseAim |
| Screen-space overlay rendering (polylines, quads, rings) | Elements, MouseAim |
| Ground-targeted ability preview (reach ring + area-of-effect indicator, hold-to-aim / release-to-cast) | MouseAim::DrawThrowPreview, Player::UpdateThrowAim, WeaponSkills |
| Line-of-fire clamp: ray-march a throw to the last free spot before a wall | TileMap::StopAtWall |
| Cooldown indicator (linear fill button) | WeaponSkills::DrawButton |
| Hit-stop / hit-pause (frame freeze on impact) | Juice, GameState.h |
| Trauma-based camera shake (smooth noise, roll, decay per second) and a spring camera kick | Camera, Juice |
| Tiered hit-stop (freeze length by hit type) | Juice::HitStop |
| One-shot sound pooling with random pitch variation | Sfx |
| Damage feedback: emissive hurt glow, screen-edge vignette, direction arrow, ghost (delayed) HP bar | Player, Juice, Hud |
| Spring-damper secondary motion (lamp sway) | Player::Update |
| Floating damage numbers (crit, element, weakness colours) with a text outline drawn at 8 offsets | Juice::Number, MonsterHit |
| Pooled particle system (physics debris cubes that cast shadows) | Juice::Debris |
| Procedural animation (squash and stretch, bobbing, wobble) | Monsters, Pickups, TileMap |
| Hit flash and wind-up flicker | Monsters::Draw |
| Expanding ring decals (scaled, fading floor quads) | Projectiles::AddRing |
| Full-screen fade transition (alpha-blended quad) | Fade |

## Title screen (the judged scene)

The first scene the executable opens (no loading screen: it loads its models as it starts). A Start / Options / Exit menu sits under the logo (keyboard or mouse); Options opens the game's settings window over the moving scene. The mouse can play with the physics (there is no player control): drag a banner, the lantern's chain or the spider with the left button and let go to watch the springs swing it back, or click the spring's water for ripples and drops. It is a looping 3D scene in a torch-lit dungeon hall (TitleStage) with the logo drawn over it (Title). It never stops: a 26-second scene plays, fades to black, resets and starts again. The hero walks in through a doorway, breaks open a diamond ore rock, turns to the camera and swings its weapon, while light falls through a high window. Each loop picks one of the four player characters at random (never the same twice in a row) and day or night: warm sunlight or cold moonlight through the window, with matching ambient light, light shaft, dust and environment map. The title has its own vivid colour grade (the post pass's saturation 1.38 and contrast 1.1, against the game's 1.05 and 1.03, with a little more bloom), richer gold sunlight and fire and deeper blue moonlight; the game's grade comes back when the title closes.

Assets: the hall is built from the free dungeon kit already in the project (asset/model/Dungeon, OBJ), the heroes and their weapons are the game's own four characters and clips (asset/model/Warrior, Miner, Mage, Rogue). Everything else (the diamond ore, its chunks and diamonds, the spring, the crystal, the banners and their emblem, the brazier, the lantern, the environment panorama and the particle texture) is generated in code.

| Required technique | How the title screen uses it | Where |
|---|---|---|
| Collision with conservation of momentum (運動量保存則) | When the hero's weapon strikes the diamond ore, the rock shatters: 12 stone chunks and 20 diamonds of different masses (stone is heavier than diamond, mass = density × r³) burst out. When two touch, they are pushed apart in proportion to 1/mass, then they exchange an impulse j = (1 + e)·v_close / (1/m₁ + 1/m₂) along the contact normal, −j to one and +j to the other, so m₁v₁ + m₂v₂ is the same before and after (restitution e = 0.55). They also bounce off the ore, the small ore rocks, the hero, pillars, barrels, the spring's rim stones and the hall's walls, and roll (the spin quaternion follows distance / radius). | TitleSim BallWorld::Collide, BallWorld::Step; TitleStage::UpdateHero, UpdateBalls |
| Parametric curves (パラメトリック曲線) | The camera rides a closed Catmull-Rom spline through 7 keyframes, and so does its look-at point. The hero walks along a cubic Bezier path, moved by distance through an arc-length table with a trapezoid speed profile, and the walk clip plays at the speed the feet move. Dust motes drift down the moonbeam and magic wisps circle the crystal on Lissajous curves. | TitleSim Curves (CatmullRomLoop, ArcBezier); TitleStage::SetCamera, UpdateHero, DrawParticles |
| Particles (パーティクル表現) | Torch and brazier flames, smoke, rising embers, diamond glints and rock dust when the ore shatters, sparkles where diamonds and stones clink, splash droplets, glitter off the diamond cluster and glints on the unbroken rock, the sword's sparkle trail, sparkles off the crystal, dust in the moonbeam and soft glows: camera-facing quads (the billboard axes come from the view matrix) built on the CPU into one dynamic vertex buffer, with gravity, drag, size and fade over life. | TitleStage::Burst, UpdateParticles, DrawParticles |
| Alpha blending (アルファブレンディング) | The spring's water (vertex alpha, plus more opacity at grazing angles), smoke, droplets and dust are alpha blended. Flames, sparkles, glows and the moonbeam (a shaft from the window to the floor, drawn with no culling; its alpha starts at 0 at the window, peaks a fifth of the way down and fades to the floor, so its edge-on sides never lay a pale band over the sky along the opening) use additive blending. All draw after the opaque scene, testing depth without writing it. The logo blocks, prompt and fades are alpha blended over the 3D scene. | TitleStage::DrawWater, DrawParticles; Title::DrawOverlay |
| Springs, rubber and cloth (バネ、ゴム、布の挙動) | Two banners on the back wall are 12 × 7 cloths built the same way as the class cloth sample (布): particles joined by springs along the horizontal, the vertical and both diagonals of every square. Each step, resultant = gravity (m × -9.8) + resistance (-v × att) + wind (with a random part and a travelling ripple so the cloth flaps). Every spring adds f1 = -k (length - natural length) along its unit vector to one end and f2 = -f1 to the other, then a = F / m, v += a dt, x += v dt. The top edge is locked, and the cloth cannot pass through the wall. The frame is split into fixed 1/600 s steps because a light banner with stiff springs needs a small dt. A lantern hangs from a chain built like the class elastic band sample (ゴムひも): 7 points, the top one locked, the last one the heavy lantern. Each point gets tension_up and tension_down = k (length - natural length) along the unit vector to its neighbours, plus gravity (m × -9.8) and resistance (-v × att), and the draft pushes the lantern. Then a = F / m, v += a dt, x += v dt in fixed 1/1200 s steps. Unlike the sample, every force is worked out before any point moves: moving each point straight away made the stiff chain blow up. A spider hangs from the ceiling beside the ore on a silk thread, built like the class spring motion sample (ばね運動): one ball (0.5 kg) on one spring (k 30, so the silk is stretchy). The ball gets resultant = gravity + tension + resistance (-att × v) + the draft, then a = F / m, v += a dt, x += v dt, and the spring is measured again: tension = -(unit vector) × k (length - natural length). At 9.4 s the spider lets out silk (the natural length grows from 0.35 m to 4 m), so it drops and bounces about 0.3 m; at 16.8 s it reels the silk back in and climbs to the ceiling. Any banner particle, chain point or the spider can be dragged with the mouse: the point under the cursor is found by projecting every point to the screen, it follows the mouse ray at the depth it was grabbed with onDrag set (as in the class samples: no forces, no velocity), and its springs pull everything else. When the ore breaks, the diamond cluster inside springs up out of the stump on a damped spring (its scale: a = k (1 − s) − c v), overshoots, wobbles and settles. | TitleSim ElasticBand, SpringMotion, Cloth; TitleStage::UpdateCloth, UploadCloth, UpdateOre |
| Water surface (水面の挙動) | A magic spring sunk into the floor, a 36 × 36 grid drawn as one triangle strip with degenerate triangles joining the rows (as in the class Wave sample). Each frame the height is the class's sine waves, y = A (sin(x k + t·speed) + sin(z k' + t·speed')), as a gentle swell, plus ripples from a 2D wave-equation height field, h' = 2h − h_prev + (c·dt/dx)²·∇²h, with damping. The rim reflects the ripples; diamonds and stones landing in the water push it down (splash), and the spring welling up keeps it moving. Normals are worked out as in class: vx = right − left neighbour, vz = the neighbours along z, normal = normalize(cross(vz, vx)). The water is alpha blended: the class WavePS sets alpha from the Fresnel term, so the diamonds on the bottom show through when you look down and it turns mirror-like at grazing angles | TitleSim WaterSurface; TitleStage::UpdateWater, UploadWater |
| Environment mapping (環境マッピング) | As taught in class (WavePS, glassPS): the hall is drawn in code into a panorama (equirectangular) picture with mip levels: stone block walls, torch glows, the moonlit window and a dark floor with glints of gold. The diamonds, crystal and water reflect the eye vector, refv = reflect(eyev, N), and look the picture up at u = −atan2(refv.x, refv.z) / 2π − 0.25, v = acos(refv.y) / π, with SampleLevel (higher mip = blurrier: diamonds 0, water 3). The Fresnel reflectance f = f0 + (1 − f0)(1 − dot(N, refv))ⁿ mixes it in. The crystal also uses refraction mapping: refract(eyev, N, 0.67) looks up the hall seen bent through it, tinted by its colour | TitleStage::CreateTextures (HallColor); shader/envMapPS.hlsl (pointLitPS with ENV_MAP) |
| Shadow mapping (シャドウマッピング) | Two kinds, both sharp: a 4096 map covers just the hall (about 270 texels per tile) with a small depth bias, and the brazier's cube is 1024 per face. To keep the frame rate up, each cube face draws only the pieces inside its 90-degree view and the brazier's reach, and the main pass skips pieces outside the camera's view. Moon- or sunlight: a directional light renders the scene's depth into the 2D shadow map, and a lid over the hall (in this shadow map; in the picture the hall is closed by a dark wooden plank ceiling on timber beams, the kit's floor turned face down) keeps it out everywhere except through the tall arched window (2 wide, 3 tall; through it you see the sky, two 1024 × 1024 PNG images we made with our own generator (reference/tools/skygen.cpp), loaded with WIC and given mip levels by GenerateMipMaps: by day a blue sky with thin cirrus and the sun, by night the Milky Way, thousands of stars (the brightest twinkle) and the moon; the sun and moon stay put. Puffy 3D clouds float past outside the window, white by day and dark at night (crossing the moon); they are lit, and drawn into the light's shadow map, so their shadows slide across the lit patch on the floor), so a patch of moonlight with the hero's shadow lies on the floor (3×3 PCF). Fire: the brazier is the shadow-casting point light, rendered into a 6-face cube shadow map every frame, so the hero, ore and pillars throw flickering shadows across the hall. Static shadow cache: the hall and both lights never move, so the first frame draws only the never-moving parts (kit, stonework, beams, brazier, the ore's stump and small rocks) into the sun map and each cube face and keeps a GPU copy of each (CopyResource / CopySubresourceRegion); every later frame starts each map from its copy and draws only what moves (hero, diamonds and chunks, ore shell and cluster, crystal, chain and lantern, spider, banners, clouds). It is baked again if a light, the map size or the bias changes. | TitleStage::DrawShadow, ApplyLook, AddLights; ShadowMap; shader/pointLitPS.hlsl |
| Morphing (モーフィング) | The clouds outside the window (white by day, dark blue-grey at night, passing in front of the moon) have four morph targets on the same vertex grid (18 × 32 directions from the cloud's centre), made very different so the change is easy to see: a round heap, a long thin streak (3.4 wide), a tall tower (1.5 high) and two big humps. Each target is a bunch of balls: along each direction the surface is where the ray leaves the balls, t = d·c + √((d·c)² − \|c\|² + r²), joined smoothly with a soft maximum. Each cloud holds a shape for 1.2 s, then blends to the next over 1.8 s, vertex by vertex, p = A + (B − A) × weight (smoothstep), on its own timing; the clouds drift slowly (0.2 m/s), so each one changes shape a few times while it crosses the window, and its smooth normals are summed again from the blended faces every frame. The same blended mesh goes into the sun's or moon's shadow map, so the clouds' shadows on the floor change shape with them. | TitleStage::BuildMovingMeshes (targets), UploadClouds, DrawClouds |
| GPU instancing (extra) | The hall is built from many copies of a few kit models. Each pass (main, sun shadow, the 6 brazier cube faces) writes the world matrices of the copies in view into a dynamic instance buffer, sorted by model, and draws each model with one DrawIndexedInstanced per material (instancedVS: the matrix comes in a second vertex buffer, one entry per copy). The flying diamonds and rock chunks are drawn the same way, one call per shape. The clouds' triangles never change, so they sit in an index buffer made once and only the 627 points of each cloud are uploaded per frame. Many draw calls become a few, which cuts the CPU time of every pass. | TitleStage::CreateInstancing, DrawKitInstanced, DrawBallsInstanced, DrawMeshInstanced; shader/instancedVS.hlsl |
| Stencil shadows (ステンシルシャドウ) | Not used on the title screen. The game itself uses the stencil buffer for the player's silhouette behind walls. | Player::DrawSilhouette |

### When each technique is on screen (one 26-second loop)

| Time | What happens | Techniques to point at |
|---|---|---|
| 0.0–1.2 s | Fade in from black; the logo blocks drop in from 0.9 s | Alpha blending (fade, logo) |
| 0.3–6.6 s | The hero walks out of the corridor, through the doorway, to the diamond ore; the camera glides low beside it | Parametric curves (Bezier walk timed by arc length, Catmull-Rom camera), skinned animation |
| ~7.0 s | The hero winds up the first attack | — |
| ~7.7 s | The strike lands: flash, the ore shatters into chunks, the diamond cluster springs up and wobbles, a burst of glints and dust | Springs (the cluster's damped spring), particles (glints, rock dust) |
| 7.7–10 s | 12 rock chunks and 20 diamonds fly, bounce and clink off each other, the ore, the hero and the walls | Collision with conservation of momentum, particles (clink sparkles), environment mapping (shiny diamonds) |
| ~8.4–8.8 s | Some land in the spring (best seen from the camera at 7.4 s, on the right past the spring) | Water surface (splash ripples), particles and alpha blending (droplets) |
| 9.4–11.5 s | A spider drops from the ceiling on its silk and bounces beside the ore (climbs back up 16.8–20.5 s) | Springs (spring motion) |
| 10.0–10.9 s | The hero turns to face the camera | Skinned animation |
| ~13.2–13.8 s | The flourish: the weapon swings with a sparkle trail and a burst at ~13.5 s | Particles (trail, burst) |
| 16–20 s | The camera tilts up to the window: the light shaft, the floor patch with the hero's shadow, the banners | Shadow mapping (window light), alpha blending (additive light shaft, dust), cloth |
| 24.5–26 s | Fade to black; the scene resets, picks a new hero and day or night | Alpha blending (fade) |

All the time, wherever the camera is: the banners billow and the lantern swings (springs and cloth); the spring wells up (water surface); the clouds outside the window change shape every few seconds, and so do their shadows (morphing, shadow mapping); the crystal over the spring mirrors the hall along with the water (environment mapping); the brazier's fire throws flickering shadows of the hero, ore and pillars (cube shadow map), and the window light casts the moon or sun shadows (2D shadow map); flames, smoke, embers, dust in the light shaft and wisps round the crystal move (particles, Lissajous curves); and the camera rides its spline (parametric curve).

Also on the title: skeletal animation. The hero crossfades between its idle, walk and two attack clips (timed from each character's clip table), drawn with the game's toon shading and outline, holding its weapon on the hand bone; long hair swings.

Build notes for submission: Release | x64 links the C runtime statically (/MT, `MultiThreaded`), and only the matching DirectXTex library is linked in each configuration. assimp-vc143-mt.dll is a separate DLL and must sit next to the .exe. The new shader shader\envMapPS.hlsl is compiled by the project (FxCompile) into shader\envMapPS.cso.
