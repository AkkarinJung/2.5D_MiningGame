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
| Texture atlasing (sprite atlas generated at runtime) | SpriteAtlas, MonsterData.h |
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
| One-shot clips with start / end trims, playback speed and animation events (impact frame) | animationModel, Player, CharacterData.h |
| Smoothstep cross-fades with per-clip blend times | Player::SetAnimation, CharacterData.h |
| Animation layering: lower-body override by bone subtree mask (legs run under upper-body attacks) | AnimationModel::SetLowerLayer |
| Bone sockets / attachment points (held weapons on the hand bones) | AnimationModel::GetBoneMatrix, Player::DrawWeapons |
| Locomotion speed matching (run clip rate follows movement speed) | Player, CharacterData.h |
| Data-driven character template (shared skeleton, clip and weapon tables per class) | CharacterData.h |
| Angular smoothing of facing (rate-limited turn, snap on attack) | Player |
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
| Floating damage numbers (crit, element, weakness colours) | Juice::Number, MonsterHit |
| Pooled particle system (physics debris cubes that cast shadows) | Juice::Debris |
| Procedural animation (squash and stretch, bobbing, wobble) | Monsters, Pickups, TileMap |
| Hit flash and wind-up flicker | Monsters::Draw |
| Expanding ring decals (scaled, fading floor quads) | Projectiles::AddRing |
| Full-screen fade transition (alpha-blended quad) | Fade |
