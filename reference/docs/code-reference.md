# Deepvein: Code Reference

Dec 3, 2026 · @Akkarin

Every file and function in the game, what it does, and why it is done that way rather than another way. Read "The frame" and "Patterns used everywhere" first: most of the "why" answers in the later tables point back to them.

The code is C++14 on the GM31 school template (Visual Studio 2026, Direct3D 11). Library code (imgui\, assimp\, DirectXTex\) is not covered.

## The frame

```
main.cpp WinMain loop
 ├─ PeekMessage            window messages (WM_SIZE -> Screen::OnResize)
 ├─ while accumulator >= 1/60 s:
 │     Manager::Update()   one fixed game step
 │       Input::Update, DebugUI::BeginFrame, Lighting::BeginFrame
 │       every object: SavePrevious()        (for smooth drawing)
 │       scene->Update(), every object: Update()
 │       remove destroyed objects, change scene if one is queued
 │       DebugUI::EndFrame                   (finishes the ImGui frame)
 ├─ wait for the frame limit (Sleep(1) + spin)
 ├─ Screen::ApplyIfRequested()               (resolution change, never mid-draw)
 └─ Manager::Draw(alpha)                     alpha = how far between two updates
       every object: BeginInterpolate(alpha)
       Renderer::Begin, Lighting::Upload
       shadow pass: moon map, then 6 lamp cube faces (every object: DrawShadow)
       sort objects back to front (camera Z)
       layers 0..3 (the world, HDR) -> Player::DrawSilhouette -> PostFX::Apply
       layer 4 (2D: fades, spinner), DebugUI::Draw (ImGui)
       every object: EndInterpolate, Renderer::End (Present)
```

**Why a fixed 60 Hz update and a free-running draw.** Gameplay numbers (speeds, cooldowns, hit-stop) are written per 1/60 s and behave the same on any machine. Drawing more often than 60 times a second would show the same picture twice, so each drawn frame blends every object between its last two updates (`GameObject::BeginInterpolate`, `BlendPos`). The accumulator is capped at 0.25 s so a stall (window drag, breakpoint) does not fast-forward the game.

**Why ImGui is built in Update, not Draw.** The game UI reads and changes game state (buttons, sliders). Building it once per update keeps it in step with the game; every frame drawn until the next update just shows the finished draw lists.

## Patterns used everywhere

| Pattern | Where | Why |
| --- | --- | --- |
| `Manager::AddGameObj<T>()` / `GetGameObj<T>()` | Game::Init, every module | The template's object registry. `GetGameObj` is a `dynamic_cast` search over the list: cheap with about 20 objects, and it returns nullptr when the object does not exist (title screen, after a scene change), so callers check and skip. |
| Static functions on a GameObject class (`Juice::Shake`, `VFX::Hit`, `Sfx::Play`) | Juice, VFX, Sfx, DebugUI | Game code can fire an effect from anywhere with one line, without holding a pointer. Each function first checks that the one instance exists, so calling it from the title screen or during a scene change is safe. |
| `namespace X { ... }` instead of a class | Lighting, ShadowMap, PostFX, Culling, Screen, FrameRate, MouseAim, SaveData, ModelCache, Sfx | Systems that exist once for the whole program and are not drawn as objects. A namespace with its state hidden in an anonymous namespace in the .cpp is simpler than a singleton class. |
| Anonymous `namespace { }` in a .cpp | almost every .cpp | File-private helpers and state: invisible to other files, so names like `g_Settings` or `Rand` never collide between modules. |
| `Settings` struct + `GetSettings()` | every tunable module | One place for every number the F1 panel can change. The F1 panel edits the struct directly, so tuning is live, and the defaults in the struct are the shipped values. |
| Plain structs in a `std::vector`, swap-and-pop removal | Monsters, Projectiles, Juice particles | Hundreds of small things updated every frame. Structs in one array are cache-friendly; removing by swapping with the last element is O(1) because order does not matter. |
| Fixed-size pools (`std::array`, `Part g_Parts[768]`) | Pickups (128), VFX particles (768), sprites (384), ribbons (48), Lighting (128 + 16) | No allocation during play, and a hard cap on cost in big fights. When a pool is full the oldest or a random slot is reused. |
| Seeded `std::mt19937` | TileMap, Monsters, Pickups, Cards | The same seed makes the same floor, so a floor can be rebuilt and bugs can be reproduced. |
| One dynamic vertex buffer, `Map(WRITE_DISCARD)` per batch | Juice, VFX, Projectiles | Particles change every frame. Building quads on the CPU into one buffer and drawing them in a few calls beats one draw call per particle. `WRITE_DISCARD` lets the GPU keep reading the old buffer while we fill a new one. |
| Baked static vertex buffers | TileMap walls, trees | Walls never move, so the whole floor's walls are built once into one buffer and drawn in one call. |
| `UpdateSubresource` | constant buffers (Renderer, Lighting, ShadowMap) | Small buffers written once per draw: the simplest correct way in D3D11. |
| Additive blend (SrcAlpha, One) | sparks, glows, ribbons, embers | Light adds up: overlapping sparks get brighter, never darker, and draw order does not matter, so additive particles need no sorting. With the HDR target, values above 1 bloom. |
| Alpha-to-coverage / alpha test | monster and pickup billboards | Pixel-art sprites are fully on or off, so cut-out transparency needs no back-to-front sorting and still writes depth. |
| `BlendPos` (Save in Update, At in Draw) | Monsters, Pickups, Projectiles | The list-based things are not GameObjects, so they get the same smooth drawing through this small struct. |
| `Culling::SphereVisible` before a draw | TileMap, Monsters, Pickups, Projectiles, Juice | Skips draw calls for things outside the current camera (main camera or any shadow camera). |
| Fog-of-war check `TileMap::IsVisible` | Monsters, Pickups, Projectiles, VFX ribbons | Unlit things (sprites, additive effects) are not darkened by the fog shader, so they hide themselves on the CPU. |
| `Lighting::LampLightAt` | Juice dust, VFX smoke and dirt | Unlit see-through effects darken away from the lamp themselves, matching the lit world. |
| Optional shader files (`fopen` before load) | PostFX, Player (characterPS), VFX ribbons, Juice instancing | A missing .cso turns the effect off instead of crashing, so the game still runs from a partial build. |
| `GamePaused()`, `MenuOpen()`, `HitStopTimer()`, `BossIntroTimer()` | GameState.h | One shared answer to "should gameplay move this update?". Hit-stop and the boss intro (`kBossIntroTime` 3.2 s) pause gameplay but not menus or world effects. |
| Text through `Tr("English")` | all UI | Code stays English; Japanese comes from asset\text\ja.txt, so translators never touch code. |

## Engine (template layer)

### main.cpp

| Function | What it does | Why this way |
| --- | --- | --- |
| `WinMain` | Creates the window, `Manager::Init`, runs the fixed-step loop above, `Manager::Uninit`. | `QueryPerformanceCounter` gives sub-millisecond time for the accumulator. `timeBeginPeriod(1)` makes `Sleep(1)` really sleep about 1 ms, so the frame limiter can sleep most of the wait and spin only the last moment. |
| `WndProc` | Window messages: close, WM_SIZE (to `Screen::OnResize`), ImGui input. | The back buffer must follow the window, and WM_SIZE is the one message that reports the new client size. |
| `GetWindow` | Returns the HWND. | ImGui, Screen and Input need the window handle. |

### Manager (manager.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `Init` / `Uninit` | Starts and stops every system in dependency order (Renderer first, then PostFX, Lighting, ShadowMap, DebugUI, SaveData, Text, Input, Audio, Sfx) and opens the Title scene. | Systems that need the device come after `Renderer::Init`; Uninit runs in reverse so nothing is released while another system still uses it. |
| `Update` | One game step (see "The frame"). | Objects are removed after everyone updated (`remove_if` + `Destory`), so nothing is deleted while another object might still be reading it this step. |
| `Draw(alpha)` | One drawn frame (see "The frame"). | Objects are sorted back to front by camera Z so see-through objects in the same layer draw correctly over what is behind them (painter's algorithm). Layers give a coarse order on top of that (layer 4 = 2D on top). |
| `ChangeScene<T>(time)` / `ChangeScene(Scene*)` | Queues the next scene. | The change happens at the end of an update, never in the middle of one, and only the first request wins. |
| `AddGameObj<T>` | `new T`, `Init`, adds it to the list. | Init right away means the object is ready to use the moment it is returned (Game::Init sets the player's position right after adding it). |
| `GetGameObj<T>` / `GetGameObjs<T>` | First / all objects of type T. | See "Patterns". |
| `GetRenderAlpha` | The alpha of the frame being drawn. | List-based things (monsters, bolts) need it for `BlendPos::At`. |

### GameObject (GameObject.h)

| Function | What it does | Why this way |
| --- | --- | --- |
| `~GameObject` (virtual) | | Objects are deleted through `GameObject*`. Without a virtual destructor the derived class's members (vectors, lists) were never destroyed: a leak on every scene change. |
| `Init`, `Uninit`, `Update`, `Draw`, `DrawShadow` (virtual) | The lifecycle hooks Manager calls. The base versions update and draw components. | `DrawShadow` is empty by default: most objects cast no shadow, and only casters override it. |
| `SavePrevious`, `BeginInterpolate`, `EndInterpolate`, `SnapInterpolation`, `LerpAngle` | Smooth drawing between updates. Position and rotation are moved part of the way for the draw, then put back. | Gameplay always sees the real position; only drawing sees the blended one. Moves over 2 units are treated as teleports and snap. Angles blend the short way round. |
| `GetMatrx` | Scale x rotation x translation (x parent). | The template's world matrix. |
| `CalcCameraZ`, `GetCameraZ` | Distance along the camera's forward axis. | The sort key for back-to-front drawing. |
| `SetDestory` / `Destory` | Marks an object for removal / removes it at the end of the update. | See Manager::Update. |
| `AddGameComponent<T>` | Adds a component (Audio, ModelRenderer, AnimationModel). | The template's component system: the object owns, updates and frees its components. |
| `GetFoward`, `GetRight` | Axes from the rotation. Camera overrides them from its target. | |

### Other template files

| File | Functions | Why |
| --- | --- | --- |
| component.h | `Component(GameObject*)`, virtual `Init/Uninit/Update/Draw`, virtual destructor | Base for things attached to an object. The default constructor is deleted, so a component always knows its owner. |
| Scene.h | virtual `Init/Uninit/Update/Draw`, virtual destructor | Base for Title, ClassSelect, Loading, Game. |
| renderer.h / .cpp | `Init`, `Uninit`, `Resize`, `Begin`, `End`, `SetDepthEnable`, `SetATCEnable`, `SetAddBlendEnable`, `SetWorldViewProjection2D`, `SetWorldMatrix`, `SetViewMatrix`, `SetProjectionMatrix`, `SetMaterial`, `SetLight`, `SetCameraPosition`, `CreateVertexShader`, `CreatePixelShader`, `GetDevice`, `GetDeviceContext`, `GetBackBuffer`, `GetDepthView`, `GetClearColor` | A static wrapper around the D3D11 device, context, swap chain, the common states and the constant buffers b0–b5. Static, because there is exactly one device. `Begin` binds the HDR scene texture when PostFX is active, otherwise the back buffer. `SetViewMatrix` / `SetProjectionMatrix` also feed Culling, so the frustum always matches the pass. `SetDepthEnable(false)` keeps the depth test but stops depth writes (for see-through effects). `Resize` rebuilds the back buffer, depth buffer, viewport and the PostFX targets. The swap chain uses the flip model (`FLIP_DISCARD`, 2 buffers; falls back to flip sequential, then the old blt copy on older Windows): Windows shows the back buffer directly instead of copying it into the compositor every frame, so less GPU work and lower latency. With tearing support, VSync off presents with `DXGI_PRESENT_ALLOW_TEARING` and really runs uncapped in a window. DXGI's Alt+Enter is turned off: the game has its own borderless fullscreen. |
| input.h / .cpp | `Update`, `GetKeyPress`, `GetKeyTrigger`, `GetMouseX/Y`, `MouseInside`, `MouseMoved`, `AnyMouseButton`; pad: `PadConnected`, `PadPress`, `PadTrigger`, `PadLX/LY/RX/RY`, `ControlModeSetting`, `UsingPad`, `PlayStationStyle`, `PadName`, `PadNeedsImGuiFeed`, `Rumble`, `RumbleEnabled`; private `UpdatePad` | `GetKeyboardState` once per update, compared with last update's copy: press = held, trigger = pressed this update. Mouse buttons read as not pressed while the cursor is over ImGui, so clicking a menu never swings the weapon. Controllers: an Xbox pad through XInput (loaded at run time) or a DualSense read straight from the HID driver (searched on a worker thread so it never hitches the game); their buttons press the matching keys, so game code reads one set of keys. An Xbox slot counts only once its packet number changes (the pad was really used): Steam, DS4Windows / ViGEm and Parsec make virtual Xbox pads that answer XInput with no controller there, so "Controller found" no longer appears without one. Every answering slot is watched and the first one used is taken. |
| audio.h / .cpp | `InitMaster`, `UninitMaster`, `GetXAudio`, `Load`, `Play`, `Uninit` | The template's XAudio2 component for music (WAV load, one voice). Sfx builds pooled one-shots on the same XAudio2 engine. |
| Vector3.h | `Vector3` with operators, `dot`, `cross`, `normalize` | The template's small vector type used by GameObject. Hot loops use plain floats or XMFLOAT3 instead. |
| Polygon2D | `Init(x, y, w, h, texture)`, `Draw` | A textured 2D quad in screen pixels (layer 4). |
| Fade | `Init(fadeOut, nextScene)`, `Update`, `Draw` | Full-screen black fade; at the end of a fade-out it calls `Manager::ChangeScene(next)`, so every scene change goes through a fade. |
| Shadow | `Init`, `Draw` | The blob contact shadow under the player (shadow.png on a flat quad). Kept on purpose: it grounds the model even when the shadow maps miss the feet, and the player does not shadow its own lamp. |
| Title, ClassSelect | `Init`, `Update`, `Draw`; Title `UpdateMenu`, `DrawOverlay`, `DrawMenu`; ClassSelect `Choose` | Title screen (the first scene, with no loading screen: `Init` calls `LoadAssets` for its models): adds the TitleStage scene and draws the block logo, a Start / Options / Exit menu and the loop's fades with ImGui's draw list. The menu takes Up/Down or W/S and Enter/Space, or the mouse (hover and click); Esc jumps to Exit. Options opens the game's OptionsMenu (added in title mode: no corner button, Esc only closes it, "Back") over the still-playing scene. Start and Exit fade to black, then Start opens the class select (through the loading screen) and Exit closes the window. Class pick: four ImGui cards in the lower part of the screen with each class's hero standing in 3D above its card (ClassShowcase); pointing at a card or hero shows it off, a click on the card button or the hero (or 1-4) stores `SelectedClass()`, makes the hero swing and starts `Loading` into `Game`. Title and Prompts open it with `Loading::Go(new ClassSelect(), ClassSelect::LoadAssets)` so the heroes load behind the loading screen. |
| ClassShowcase | `LoadAssets`, `SetLayout`, `SetHover`, `SetChosen`, `HeroAt`, `Pose`, `DrawHero`, `DrawPedestals` | The class select's 3D row: the four heroes (skinned, toon-shaded, inverted-hull outline, weapon on the right-hand bone) on stone pedestals with glowing rings, lit by the town sun preset, a light per hero in its class colour and a warm key light. Kept cheap: GPU skinning, no shadow passes (a soft contact shadow is baked into each pedestal top's vertex colours), no hair physics, and the idle heroes are posed on alternate frames (the one you point at, every frame). `SetLayout` fits the camera so the feet stand just above the card window and each hero is centred over its column. The hero you point at turns to face you and plays its flourish once (blended over 0.2 s), its rim light and ring glow up; the chosen one swings. Clips advance by the render alpha, so they stay smooth at any frame rate. The scene's lighting, shadow and clear settings are saved in `Init` and put back in `Uninit`. | A 3D preview sells each class better than stat bars; it reuses the game's own character pipeline, so no new shaders or assets. |
| TitleStage | `LoadAssets`, `Init`, `Update`, `Draw`, `DrawShadow`, `LoopTime`, `Clock`, `SetMouseBlocked`, `GrabHint`; private `UpdateMouse` (drag the banners, chain and spider, click the water) | The title's 3D scene, which loops every `kLoopTime` (26 s): a dungeon hall built from the kit OBJs, closed by a wooden ceiling (the kit's dark wood floor turned face down, with three timber beams). A random hero each loop (one of the four player models) walks in on a Bezier path, breaks a diamond ore rock (it shatters into chunks and a diamond cluster springs up out of it), and rock chunks and diamonds burst out, collide and splash into a wave-equation spring; it then turns and swings its weapon. Each loop is day or night at random (`ApplyTimeOfDay`). The camera rides a Catmull-Rom spline, two cloth banners and a spring chain swing in the draft, and the clouds outside the window morph between four targets (and so do their shadows). Diamonds, crystal and water use envMapPS (a code-generated cube map of the hall). Moon- or sunlight through the window uses the 2D shadow map (4096, sharp) and the brazier the cube shadow map. `ApplyLook` swaps in the title's lighting and a more vivid PostFX grade, and `Uninit` puts the game's settings back. See techniques-used.md, "Title screen". |
| TitleSim | `ElasticBand`, `SpringMotion`, `Cloth`, `BallWorld`, `WaterSurface`, `Curves` | The title's CPU physics, with no Direct3D: the elastic-band chain, the spider's spring motion and the spring cloth (the class formulas, fixed Euler steps), momentum-conserving sphere impulses, a 2D wave-equation height field, Catmull-Rom and arc-length Bezier curves. |
| Loading | `Init`, `Update`, `Uninit` | Runs `Game::LoadAssets` on a `std::thread` while a `Spinner` turns, waits at least `kMinTime` so it never flickers, then fades into Game. The worker only does file and Assimp work (ModelCache): the Manager list and the device context are not thread-safe. |
| Spinner | `Init`, `Update`, `Draw`, `SetSpeed`, `SetAlpha` | The loading icon: a 2D quad rotated around its centre. |
| Game | `LoadAssets`, `Init`, `Uninit`, `Update` | `Init` adds every game object in update order (comments in Game.cpp say why each one is where it is: VFX after Player because it reads the pose, Cards after Player so a level-up opens the same frame, OptionsMenu after Prompts and Crafting so they get Esc first). `Update` saves the deepest-floor record when the floor changes. |

### Timing, screen, culling and loading helpers

| File | Functions | Why |
| --- | --- | --- |
| FrameRate | `GetSettings`, `FrameDrawn`, `Fps` | Frame limit and VSync, and the measured drawn FPS (ImGui's own counter would show the update rate). |
| Blend.h | `BlendPos::Save`, `BlendPos::At` | See "Patterns". |
| Screen | `GetSettings`, `Width`, `Height`, `Apply`, `RequestApply`, `ApplyIfRequested`, `OnResize`, `ResolutionCount`, `GetResolution`, `GetMonitorSize` | Window mode and resolution. UI code only *requests* a change; the main loop applies it between update and draw, because resizing the swap chain mid-frame would break the frame being drawn. |
| Culling | `SetView`, `SetProjection`, `SphereVisible`, `BeginFrame`, `LastFrame`, `GetSettings` | Six frustum planes taken straight from view x projection (Gribb–Hartmann), so the same code works for the perspective camera, the orthographic moon box and the 90° lamp cube faces. Spheres are the cheapest bound to test. |
| ModelCache | `Preload`, `Take`, `Clear` | Assimp imports are the slow part of starting a run and touch no D3D, so the loading thread imports them ahead and the model takes the finished scene later. A mutex makes it thread-safe. |
| MeshSimplify | `Simplify`, `Progressive::Build`, `Indices`, `MinTriangles` | Level of detail without a library: quadric edge collapse (Garland & Heckbert) onto existing vertices, so UVs, normals and bone weights stay valid and only the index list changes. Seams, borders and joints are protected so the model does not tear. `Progressive` records every collapse once so any level is a fast replay. |
| SpriteAtlas.h | `Build`, `CreateQuad`, `CreatePointSampler` | Builds the 8x8 pixel-art sprites from the data tables into one texture at startup (no image files), one quad per sprite, and a point sampler so pixel art stays sharp. |
| Util.h | `SafeRelease`, `Rgb`, `PackRgb`, `Lighten` | Helpers that six modules used to copy. `SafeRelease` releases a COM object and nulls the pointer, so a double release or a never-created object is safe. Colours in the data tables are 0xRRGGBB integers (easy to read and write); these convert to and from 0..1 floats for shaders. |

## Models and animation

| File | Functions | Why |
| --- | --- | --- |
| ModelRenderer (modelRenderer.h / .cpp) | `Load(file, flipU)`, `Preload`, `PreloadAsync`, `StopPreload`, `UnloadAll`, `Draw`, `DrawInstanced`, `SetFlash`; private `LoadModel`, `LoadObj`, `LoadMaterial` | The template's OBJ loader, used for the held weapons and town props. Models are kept in a static pool by file name, so the same mesh is loaded once however many objects use it. `flipU = false` for Blender exports with ordinary UVs. Faces with any number of sides are split into a fan of triangles (the template only handled 3 and 4; Blender exports can have 5+). `map_Kd` paths are read relative to the .mtl, so asset packs need `../Textures/X.png`, not the artist's `C:/X.png`. Textures get mipmaps at load (`GenerateMipMaps`: no shimmer on distant leaves) and are shared between models by file name (`g_TextureCache`, one AddRef per subset), so ten tree models load the bark texture once. `PreloadAsync` loads a list of files on a background thread (COM initialised there for WIC); one recursive mutex covers the pool and the texture cache for each model load, so `Load` on the game thread either finds the model or waits for the one in progress. `StopPreload` (Manager::Uninit) skips the rest and joins. `UnloadAll` (Manager::Uninit, after every object is gone) releases the pool's buffers and textures, so the D3D debug layer reports no live objects at exit. `WaitPreload` blocks until the thread is done; `Game::LoadAssets` calls it on the loading screen's worker thread, so the spinner stays up until the models are in (otherwise `Game::Init` would wait for them on the main thread after the fade: a black screen). Binary cache (`ReadMeshCache`, `WriteMeshCache`, `LoadTextureCached`): after the first parse, the finished vertex, index and subset arrays go to `cache\mesh\*.bin` (header with the OBJ's and MTL's size and time; any change rebuilds it), and textures with their mipmaps to `cache\tex\*.dds` (the PNG's size and time in the name). Later runs read raw bytes: no fscanf parsing, PNG decode or mipmap generation. Files are written to `.tmp` and renamed, so a crash never leaves half a file. The `cache` folder is gitignored and safe to delete. |
| AnimationModel (animationModel.h / .cpp) | `Load`, `LoadAnimation`, `SetLoop`, `Update(clip1, frame1, clip2, frame2, blend)`, `Draw`, `SetEmission`, `SetLowerLayer`, `GetBoneMatrix`, `SetSkinShaderOverride`, `SetTargetHeight`, `SetDetail`, `GpuSkinning`, `UsesGpu`, triangle counts; private `CreateBone`, `UpdateBoneMatrix`, `CreateGpuSkinning`, `UploadBones`, `SkinOnCpu`, `FitToHeight`, `FindUpperBody`, `SetIndices` | Skinned FBX characters. `Update` blends two clips (cross-fade) and, below the spine, a third (the leg layer) so the player can swing while running without foot sliding. GPU skinning: static vertex buffers carry bone indices and weights, one matrix per bone goes to b8 each update, and `skinnedLitVS` blends on the GPU (the CPU path stays as a fallback and for comparison in F1). `GetBoneMatrix` is the socket for held weapons. `SetTargetHeight` scales any model to the same height, so swapping models needs no tuning. Performance: a model in many parts (the Warrior: 50 meshes, 50 textures) keeps every mesh in one merged vertex/index buffer and a per-mesh draw cache (texture, colour), so Draw does no Assimp or string lookups and skips repeated material uploads; `SetUntextured(true)` passes (shadow, outline, stencil) draw the whole model in one call. Update matches each clip's channels to the bones once (`Channels`) and walks the node tree as a flat parent-index list. |
| CharacterData.h | `CharacterTable`, `WeaponMeshTable`, `WeaponMeshFor`, `GetCharacterSettings` | The character template as data: per class the model, clip files, hand bones and grips; per weapon mesh its grip point, length and rotation. Adding a class means a new row, not new code. |

## Gameplay

### Player (Player.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `LoadAssets` (static) | Preloads the FBX model and clips on the loading thread, decodes the model's embedded textures there (`ModelCache::PreloadTextures`, several threads) and loads the weapon meshes (`ModelRenderer::Preload`). Game::LoadAssets also calls `VFX::PreloadTextures`. Everything `Game::Init` does runs after the fade with nothing drawn, so slow work belongs here; `Game::Init` prints each object's Init time to the VS Output window (`[Game::Init]`). | See ModelCache. |
| `Init` | Class stats from `kClass`, starter weapon, bag, model, clips, weapon meshes, shaders for the toon / dither / outline passes, the behind-walls stencil state, the blob shadow. | All per-class numbers come from tables, so Init has no class-specific code except the table lookups. |
| `Update` | Timers, input, buffers, the state machine (`UpdateGround` / `UpdateAttack`), turning, gravity and friction, dashes, `MoveAndSlide`, the animation clock, `UpdateAction`, lamp, vein breaks, potions, skills. | Everything that changes the player happens in one fixed step. While `GamePaused()` it returns early (except during hit-stop, which keeps a skill press buffered). |
| `UpdateGround` | Movement input, aim, attack and skill presses, the run / idle clip and its playback speed (`RunPlayback`). | Run playback follows real speed so the feet match the ground. |
| `UpdateAttack` | Counts the attack cooldown, then back to ground. | Walking still works while swinging; only the cooldown is a state. |
| `StartAttack` | Aims, picks the clip (combo swing 1–3, mining swing or cast), starts the action. | The aim is taken at the start so the swing goes where you pointed even if you move. |
| `PlayAction`, `UpdateAction` | Plays a one-shot clip with a hit moment; fast before the hit (wind-up), normal after (follow-through). | Damage lands on the impact frame, not on the button press: this is what makes hits feel connected (see player-character-and-combat.md, P1). |
| `OnActionHit` | The hit moment: `DoAttack`, mining, bolts, sounds, hit-stop, `VFX::Swing`, `Juice::Slash` (unless VFX replaces it). | |
| `DoAttack(angle, scale)` | Melee: `Monsters::HitInArc` + `TileMap::BlocksInArc`; bolt weapons: `Projectiles::FireBolt`. | The weapon table decides melee or bolt, so one function serves all 15 weapons. |
| `RollDamage`, `AttackNow`, `GetAttack`, `GetCrit` | Base + weapon attack, crit roll (double damage). | |
| `AimAngle` / `AimAt` | Mouse aim point, else the nearest visible monster in reach, else facing. | Keyboard players keep auto-aim; mouse players aim exactly. |
| `AimPoint`, `ThrowTarget` | Targeted throws (bombs, Dynamite, Meteor, Toxic Cloud): the cursor point clamped to the reach, or with the keyboard a set distance toward the auto-aim target. `ThrowTarget` then pulls the point back with `TileMap::StopAtWall`. | One place decides where every thrown thing lands, so the preview circle and the real throw always agree. The wall check stops bombs from hopping over thin walls (the arc only checked where the bomb was each frame). |
| `UpdateThrowAim`, `DrawAimPreview` | Hold E (or the Miner's skill key) to aim, release to throw; while held, `MouseAim::DrawThrowPreview` shows the reach and the landing area. A menu or death cancels the throw. | The preview is drawn before the pause check, so it stays up during hit-stop; a tap made during hit-stop and already released throws at once, so no press is lost. |
| `Reach`, `Arc` | Weapon reach and arc after cards. | |
| `UseSkill` | The class skill (Shadow Dash, Frost Nova, Dynamite, Whirlwind...). | One switch on the class. |
| `StartDash`, `Blink`, `BlinkTarget` | One dash routine for all dash skills; blink stops at the last free spot before a wall. `BlinkTarget` only works out that spot (used by the Blink preview). | Dashes move in 4 substeps per update so fast dashes cannot skip through monsters or walls. |
| `MineTile`, `GetMinePower` | Mining through `TileMap::MineBlock`; pickaxe tier gate; drops ore as pickups. | |
| `QueueVein`, `UpdateVein` | Earth weapons: ore of the same tier next to a broken block breaks a moment later. | A queue with timers gives the chain its ripple; it is dropped on a new floor (seed check). |
| `TakeDamage` | Armor, i-frames, god mode, hurt flash, Juice hurt feedback, death. | Returns whether it hurt so callers (Thorns) know. |
| `GainXp`, `OnKill`, `ApplyCard` | Combat levels queue a card pick; Leech heals; each card is one case. | Card numbers live in CardData.h; only the effect is code. |
| `SetPickTier`, `SetArmorTier`, `SetLampTier`, `ApplyUpgrade`, `EquipWeapon`, `CanUseWeapon`, `GiveWeapon` | Crafted gear and weapons. | Raising armor adds the max-HP difference, so crafting never loses HP. |
| `HasLantern`, `SetHasLantern` | Whether the player has a lantern at all. On by default (every run starts with the Old Lantern); the tutorial turns it off until its craft step makes the Old Lantern. No lantern: no lamp light. | The tutorial teaches crafting by making the lantern, yet a played and a skipped tutorial must reach the dungeon with the same lantern. A flag keeps the lamp tiers unchanged. |
| `ThrowBombItem`, `PlaceTorch`, `DrinkPotion`, `AddToBagOrDrop`, `DropBagSlot` | Bag items. | Anything that does not fit in the bag drops at your feet, so nothing is ever lost. |
| `SetAnimation` | Cross-fades to a clip. | A looping clip the legs already play continues in step (no foot pop). |
| `Draw` | The skinned model (toon shading, outline pass), the held weapons. | |
| `DrawWeapons`, `WeaponMatrix`, `GetBlade` | `WeaponMatrix` turns weapon-mesh space into world space for one hand: grip to origin, scale to length, table rotation, into the hand's grip spot, the hand bone, the player. `DrawWeapons` draws with it; `GetBlade` gives the blade's base and tip for the sword VFX. | One shared chain, so the trail always sits exactly on the drawn blade. |
| `DrawSilhouette` | The parts of the player hidden by walls: dithered or flat class colour. | Drawn after the whole world so every wall is in the depth buffer; a stencil marks where the player was drawn normally. |
| `DrawShadow` | Model and weapons into the shadow maps (not the lamp pass). | The lamp is inside the player: the player must not shadow its own lamp. |
| `UploadCharacterBuffer` | The character constant buffer (rim, toon bands, outline, flat colour). | |
| Accessors (`IsSwinging`, `GetSlashDir`, `GetAttackAngle`, `GetHp`...) | Read-only state for VFX, HUD, Juice. | Other modules read the player but never change it except through these functions. |
| file-private `RunPlayback`, `Smooth`, `ReadShader` | Run clip speed from move speed; smoothstep; read an optional .cso. | |

### TileMap (TileMap.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `Generate(seed, floor)` | Builds a 48x34 floor: walls, pillars, broken wall runs, start and stairs, ore, then the wall mesh and visibility. Floor 0 calls `GenerateTown`. | Seeded, so the same floor can be rebuilt. Stairs go on the tile farthest from the start (`ComputeDistances`). |
| `GenerateArena`, `FinishFloor`, `OpenStairs`, `IsForestFloor`, `IsBossFloor` / `IsBossArena`, `StairsOpen`, `GetBossPosition` | Floors 3-5 are forest. Floor 5 is the boss arena: an oval clearing with six 2x2 tree clumps, no ore, a fixed start (near end), boss spot and stairs (far end). The stairs stay a floor tile (`m_StairsHidden`: no marker, light or map square) until `OpenStairs` when the witch dies. `FinishFloor` is the shared end of every dungeon floor (wall mesh, ore, decor, fog). | The arena is hand-shaped instead of random so the fight is fair and readable; hiding the stairs as a floor tile means the stairs prompt needs no special case. |
| `ComputeDistances` | Breadth-first steps from the start. | Guarantees the stairs are reachable and as far away as possible. |
| `PlaceOre` | Ore grades by floor depth (Motherlode card: richer). | |
| `FindVisibleWalls`, `BuildWallMesh` | Only walls touching open floor are kept; their faces are baked into one vertex buffer. | Hidden surface removal at bake time + static batching: the whole floor's walls in one draw call. |
| `GenerateTown`, `BuildTreeMesh`, `DrawTown`, `RebuildTownDecor` | Floor 0: grass (the floor quad runs `kTownMargin` = 16 tiles past the map edge), hedges, the gate, and the nature models (TownDecor). The code-made trees are the fallback when the models are off or missing. | `RebuildTownDecor` clears the solid-prop grid and asks TownDecor to place everything again (also the F1 button). |
| `Get`, `Set`, `Blocks`, `IsStairs`, `GetOreGrade` | Tile queries. Outside the map counts as Wall. `Blocks` is also true on a tile a town prop stands on (`m_PropSolid`). | Treating outside as wall removes every bounds check from callers. |
| `MoveAndSlide`, `BoxHits` | Moves on X, then on Z, each blocked by solid tiles. | Moving one axis at a time makes bodies slide along walls instead of sticking. |
| `StopAtWall(ax, az, bx, bz)` | Walks from a to b in 0.1-tile steps and moves b back to the last spot that is not a wall or block. | Used for throw targets: a point test is enough for a bomb (Blink uses the player's box instead). |
| `BlocksInArc` | Rays fanned across a swing; each stops at the first wall or block. | A swing mines only what it can actually reach, never through a wall. |
| `MineBlock` | One mining hit; returns a `MineResult` (hit, locked, broken, grade). | Returning a struct lets the caller pick feedback (chips, "Need a pick", break). |
| `AddTorch`, `TorchCount` | Placed torches. | |
| `UpdateVisibility`, `CanSee`, `IsVisible`, `RevealAll`, `AnimateFog`, `UploadFog`, `BindFog` | Fog of war: tiles in line of sight and lamp radius are visible; seen tiles stay remembered and dimmed. The result goes to the shader as a small texture (t3). | Visibility is only redone when the player changes tile, the lamp radius changes or a block breaks. A texture lets the pixel shader fade fog smoothly per pixel. |
| `WobbleOffset` | Sideways shake of a block that was just hit. | |
| file-private `CrackWalker`, crack stages in `BuildOreMeshes`, drawn in `DrawOreBlock` | Ore blocks crack in 3 stages (any damage, 40%, 70%). Per rock shape, each stage is one vertex buffer of thin dark strips on the rock's surface, built at Init: a crack is a jagged line walked over the surface (turn the heading a little round the normal, step, cast a ray from the rock's centre to land back on the surface), with forking branches that narrow toward the end. Stage 1 is a three-way star from one impact point on top, stage 2 adds longer forking cracks between them, stage 3 adds cracks from new points; each stage keeps the last one's cracks, so cracks only grow. Drawn dark with a faint glow of the ore's colour, with the rock's own world matrix. F1 > Juice > Block cracks. | Built in code like the rocks (no texture, no UVs needed, self-made). Locked ore takes no damage, so it never cracks: the pickaxe gate reads at a glance. Lifted 0.012 off the faces to avoid z-fighting. |
| `Draw`, `DrawShadow` | Floor, baked walls, ore blocks, torches. | |
| file-private `MakeVertex`, `AddFace`, `AddTri`, `CreateVB`, `LoadTexture`, `CreateTextureRGBA`, `Pixel`, `MakeHedgePixels` | Mesh and texture building. | |

### TownDecor (TownDecor.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `Init`, `Uninit` | Loads cutoutPS (if built) and shadowAlphaPS, makes a no-cull rasterizer state. | Leaf and grass cards are single planes, so both sides must draw. |
| `PreloadModels`, `LoadModels` | `PreloadModels` (Title::Init) hands every model file to `ModelRenderer::PreloadAsync`, so they load while the title and class select are up. `LoadModels` makes one `ModelRenderer` per kind on the first build; with the preload done, each is a pool lookup. A missing file is skipped; the flower and petal models are not loaded or placed (`Unused`). The green bush is `Bush_Leafy` (Bush_Common_Flowers with its Flowers faces cut out, made for the game); the red Bush_Common is a 20% accent. | The OBJ loader asserts on a missing file; checking first keeps a half-copied asset folder from crashing the game. Models stay in ModelRenderer's pool, so the town loads them once per run of the program. |
| `Build(seed, layout, solid)` | Places everything: 1. forest (jittered grid, also `layout.margin` = 16 tiles past the map edge so the camera never sees the sky, trees lower south of the field so they never hide it), 2. bushes outside the hedges, 3. two dead trees by the gate, 4. stone path start -> gate, 5. rocks with mushrooms (solid), 6. corner bushes (solid), 7. clumps of grass and clover, 8. grass, clover, low plants and pebbles, 9. ferns along the inner hedges. | Seeded like the floors, so a seed always gives the same town. Each kind has a measured size (`kKinds`) and is scaled to a target height in tiles, so mixed packs line up with the 1-unit player. A clear-zone test keeps the path, start and gate free; a list of placed spots stops props piling up. Props are sorted by model. |
| `Draw(litPS)`, `DrawShadow`, `DrawProps`, `DrawKindInstanced`, `CreateInstancing` | Draws the props with cutoutPS, culling off; the shadow pass alpha-tests with shadowAlphaPS and skips props lower than 0.45 (`CastsShadow`). Instanced: for each model, every copy's bounding sphere is tested against the current pass's frustum, the visible copies' world matrices go into a dynamic instance buffer, and `ModelRenderer::DrawInstanced` draws them all (instancedVS, one DrawIndexedInstanced per material). `m_KindStart` marks where each model's copies start in the sorted list. | Cut-out instead of blending: leaves write correct depth and need no sorting. Without cutoutPS.cso it falls back to alpha-to-coverage. |
| `Update(playerX, playerZ, dt)`, `PropWorld` | Grass sway: each grass, clover, fern and plant prop has a spring (lean and lean speed). Inside `swayRadius` the player pushes its top away, harder the closer; the spring (stiffness 70, damping 7) pulls it back with a wobble or two. A small wind adds a lean that drifts across the field. `PropWorld` builds scale x turn x lean x position, where the lean is a shear that moves the top and keeps the base on the ground (height shortened so blades keep their length). Called from `TileMap::Update` in the town. | All on the CPU, in the per-copy world matrix, so it works unchanged with instancing, the one-by-one fallback and every shader. Props at rest with no push are skipped. |
| `BuildCave`, `FinishBuild` | Dungeon floors: about 6 patches (9 x cover, default 0.7) (2 to 4.5 tiles across, thick in the middle) of grass, clover, mushrooms and pebbles over open floor tiles, ferns and plants next to walls, plus a few lone tufts. Called from `TileMap::Generate` (through `RebuildTownDecor`). Sways like the town grass; nothing blocks. | cutoutPS applies the fog of war, so unseen grass stays dark. Ore tiles and the stairs get none, so mined tiles stay bare rock. |
| `Settings` | enabled, shadows, density, instancing, sway (strength, radius, wind), caveGrass, caveDensity (F1 > Floor in the town, with the visible-copy and draw-call counts). | Instancing off draws one by one, for comparing; it is also the fallback without instancedVS.cso. |

### Monsters (Monsters.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `PopulateFloor`, `Spawn`, `RandomType` | Monsters for a new floor; random types weighted by floor. | |
| `BuildFlow`, `Flow`, `Steer` | A flow field: breadth-first steps from the player's tile over the whole floor; each monster walks downhill. | One search serves every monster (instead of one path per monster), and it naturally routes around walls. Rebuilt only when the player changes tile or a block breaks. |
| `Update`, `UpdateOne`, `UpdateBrute` | Wake on sight, move per type (slime hops, bat zigzag, goblin chase, brute charge), telegraphed attacks (ready, wind-up, lunge, recover), statuses, contact damage, respawns. | Telegraphs make attacks fair: they only hurt during the lunge, and the angle locks at the wind-up so you can step aside. |
| `Damage` | One hit: weakness multiplier, crit / executioner / venom, element statuses (`ApplyElement`), knockback, hit reaction, Juice feedback, death and drops. | Every way of hurting a monster goes through one function, so elements and feedback are always consistent. |
| `ApplyElement`, `OnDeathEffects` | Burn, chill / freeze, shock chains, poison, stagger; burn spread and frozen shatter on death. | |
| `HitInArc`, `HitInRadius`, `HitAtPoint`, `HitPierce`, `HitOnce`, `HitAlongDash`, `StunInRadius`, `FreezeInRadius`, `FreezeOnce`, `NewHitId` | Hit shapes for swings, explosions, bolts, piercing bolts, waves and dashes. | Hit ids make a piercing bolt or a dash hit each monster once even though it overlaps it for several updates. |
| `FindTarget` | Nearest visible monster in reach. | Auto-aim. |
| `DrawPos` | Where the monster with a given `uid` is drawn over the coming update (the middle of its blended step); false once it is gone. Every `Monster` gets a `uid` in `Spawn` that is never reused. | Effects drawn with ImGui (the chain-lightning lines) are built once per update, so they follow a monster by its `uid` instead of keeping a pointer into the list, which changes as monsters spawn and die. |
| `RemoveDead`, `KillAll`, `ApplyStatusAll`, `Count`, `AwakeCount`, `Frozen` | Upkeep and F1 tools. | |
| `Draw`, `DrawShadow`, `FrameFor`, `DrawY`, `Mirror` | Billboards from the animated Lantern Depths sheet (`asset/Monster/Lantern Depths/dungeon-atlas.png`, 32x32 cells, 4 idle + 4 attack frames), flipped to face the way the monster moves or looks; hit flash and status tints, HP bars (white outline, dark background, bright red fill; hurt monsters only), death dissolve. | Alpha-tested quads, so no sorting is needed and shadows show the sprite's silhouette (`shadowAlphaPS`). |
| `UpdateWitch`, `WitchAction`, `WitchCue`, `UpdateStars`, `BuildAttackWarnings`, `GetBoss` | The Gloamleaf Witch (floor 5 boss): walking to keep her distance, picking a move, each move's hit / cast moment (Branch strike, Gilded orb magic balls through `Projectiles::FireHostileOrb`, Starfall marks with `VFX::MeteorMark` and the stars landing in `UpdateStars`, Wildflower mend), phase 2 under half HP; `BuildAttackWarnings` builds red outlines on the ground over the area each move will hit (strike fan, orb strips to the first wall or ore, Starfall circles), from the same numbers as the hits, also while paused: flat triangles just above the floor (a pale fill, a dark band, the red line) in `m_WarnVerts`, which `Draw` uploads to a dynamic buffer and draws before the sprites, unlit, depth-tested but not written, so monsters, the player and walls cover them. It draws the same outlines for normal monsters: a square-ended path (a rectangle) for each lunge (wind-up and lunge, `kAttack` lunge speed × time, body radius + `kLungeReach` wide), the brute's charge path (`kBruteWindUp`, `kBruteChargeSpeed` × `kBruteChargeTime`, body wide), both stopped at the first wall or ore, and the Chomp Bomb's blast circle (`kChompBlast`) during its fuse; none for monsters hidden in the dark, frozen or dying; `GetBoss` for the HUD bar. The first time she wakes on a floor (`m_BossMet`), Monsters starts the boss intro (`Camera::FocusBoss` and a low cast sound); while it runs she is always shown, even outside the lamp's sight. `Damage` cancels her heal when hit before it finishes, skips Executioner for her and opens the arena's stairs on her death; her corpse plays her death clip (`MonsterCorpse::hold`) before the dissolve. All numbers are the `kWitch...` constants; the pattern is written up in dev-guide-v2.md. | Her moves reuse the clip timings of the art (`kWitchClip`, cue frames from the pack's README), so each hit lands on the frame that shows it. |
| `BindSprite` | Binds the texture and quad for a frame: the shared atlas and its fixed quads, or for the witch her own texture (8 clips x 8 facings) and one dynamic quad whose UVs are written before each draw. | One dynamic quad instead of 640 fixed ones for her 8 facings x 8 clips x up to 10 frames. |
| `ChompExplode` | The Chomp Bomb's blast (1.6 tiles): Juice explosion, light flash and ring; the player takes its attack if still inside, other monsters twice that; no blocks break. Runs when its fuse (the attack wind-up, 0.9 s in `kAttack`) burns down in `UpdateOne` (no XP or drops), or when `Damage` kills it mid-fuse. Freezing or stunning it cancels the wind-up, so it puts the fuse out. | It hurts other monsters with its own loop over `m_List`, not `HitInRadius`: that removes dead monsters, and the blast can run inside a loop over the list (`UpdateOne`, chain blasts). The dead are removed after those loops as usual. |
| file-private `Recolour`, `LoadRgba`, `Squint`, `AngleDiff`, `ClearLine`, `GooColor` | Hue / saturation / brightness shift of one atlas pixel (the first `HueBand` that holds its hue), PNG to RGBA8 loading, the Chomp Bomb's fuse face (`Squint`: its eyes repainted as a squeezed-shut "> <" on copies of its front and side idle frames, made at load because the free pack has no attack frames), signed angle difference, line of sight (walls block, ore does not), splat colour (`MonsterArt::goo`). | `Init` loads the sheet and builds its own atlas with one row per monster type, recolouring the Ember Slime (orange Brine Slime) and the Frost Bat (ice-blue Gutter Bat) at load, so no extra art files are needed. `FrameFor` loops idle with the sheet's frame times (each monster out of step) and follows the attack telegraph: wind-up frame 4, strike 5 (lunge or charge), 6 and 7 while recovering. One quad per type, frame and facing (`m_FrameVB`), feet on the cell's floor point (16, 28); HP bars use their own plain quad (`m_BarVB`). |

### Projectiles (Projectiles.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `FireBolt` | A bolt with the weapon's speed, pierce, burst and colour. | Bolt behaviour comes from the weapon table. |
| `FireWave` | Sword Wave: pierces every monster once, stops at walls. | |
| `ThrowBomb`, `QueueExplosion`, `Explode`, `SoftBlast` | Dynamite (arc to the target), Chain Blast delays, full and soft explosions. | Soft blasts hurt but do not mine (bolt bursts, shockwaves) unless the skill says so. |
| `Clear` | Drops everything in flight (bolts, waves, bombs and queued blasts, rings, stuck arrows). Called by `Prompts::BuildNextFloor`. | The game freezes behind the loading screen, so without it a bolt, a witch orb or a bomb would carry on at the same coordinates on the new floor's map. |
| `FireHostileOrb` | A monster's shot (the witch's Gilded orb): a round bolt with `hostile` set, drawn bigger (0.55) with `VFX::ArcaneTrail` in its colour; it stops at walls and ore without mining and hurts only the player. | Reuses the bolt flight, substeps and drawing; one flag swaps the target. `ArcaneTrail` takes optional halo / pale colours (default the staff's violet). |
| `AddRing` | A growing ring (visual only). | |
| `EndBolt` | The bolt's burst where it stops. | |
| `Update`, `Draw`, `Count` | Movement and hits; billboards hidden in fog and off screen. | Moving in substeps stops fast bolts from skipping through thin walls. |

### Pickups, Inventory, Crafting, Cards, WeaponSkills, Elements

| File | Functions | Why |
| --- | --- | --- |
| Pickups | `Spawn`, `Place`, `DropFromPlayer`, `Clear`, `Count`, `CountOf`, `Update`, `Draw`, `DrawShadow`, static `DrawIcon`; private `NewItem`, `Collect` | Floor loot in a fixed pool of 128. Items pop up, bounce, are pulled in by a magnet radius and go into the bag; with a full bag they wait and retry. Dropped items are not picked up until you step away, so dropping is possible at all. `DrawIcon` draws a material's floor sprite (tinted like on the floor) into an ImGui draw list as a UI icon for the HUD bag, the craft bag and the cost chips. It wraps the image in two draw callbacks: the first binds ImGui's nearest-pixel sampler so the 8x8 pixel art stays sharp, the second (`ImDrawCallback_ResetRenderState`) puts ImGui's own sampler back. There are no separate icon files: the item art is the floor sprites. |
| Inventory | `Clear`, `SlotCount`, `SetSlotCount`, `GetSlot`, `UsedSlots`, `Count`, `Room`, `Add`, `Take`, `CanPay`, `Pay`, `RoomAfterPay`, `RemoveSlot` | The bag as a fixed array (no heap). `RoomAfterPay` works on a copy so the craft menu can check "will the result fit after paying?" without changing the bag. |
| Crafting | `Init`, `Update`, `GetSettings`; private `DrawMenu`, `Row`, `WeaponRows`, `CardList`, `CanAfford`, `Pay`, `Crafted` | The C menu. Left: the bag grid (item icons, count, drop button) and the equipped gear. Right: two tabs, Craft (picked every time the menu opens) and Cards (`CardList`: each owned card's icon in a rarity outline, name, count, stack limit and effect). `Row` draws one recipe (name, its explanation on the line under it, cost chips with item icons, a button) and returns true when pressed, so every recipe is one `if (Row(...))`. In the tutorial only the lamp row shows: the Old Lantern for 2 copper and 2 gel. |
| Cards | `QueueKillLevelUp`, `Grant`, `Owned`, `TotalOwned`, `IsPicking`, `OddsFor`, `DrawIcon`; private `DealHand`, `Choose` | Level-ups queue picks; the pick screen deals 3 cards with rarity odds from the monster's tier, shifted by level and Prospector. `DrawIcon` draws a card's picture (the level-up card's icon) as a UI image for the C menu's Cards tab, from the textures the pick screen already loads. |
| WeaponSkills | `Init`, `Update`, `GetTimer`, `GetCooldown`, `ResetCooldown`, `GetSettings`; private `Use`, `UpdateEvents`, `DrawButton`, `DrawAimPreview` | The weapon's Z skill. One shared cooldown across weapons (no free cast by swapping). Delayed parts of a skill wait in an event queue. Meteor, Toxic Cloud and Blink are targeted (table `Targeted`: reach, keyboard distance, radius): hold Z / middle click to see where they land, release to cast. The on-screen button casts at once with auto-aim, because the cursor is on the button, not the floor. |
| Elements | `Multiplier`, `Color`, `AddLightning`, `GetSettings`; private `DrawLines` | Weakness multipliers and chain-lightning lines, drawn with ImGui's background draw list (no shaders needed). Each line remembers the two monsters' `uid`s and is placed again every update on them (`Monsters::DrawPos`: the middle of each monster's blended step, because ImGui drawing is built once per update and shown until the next), so it stays on them as they move; a monster that dies keeps its last spot. The weakness diamonds over monsters were removed (Dec 14, 2026). |

## Effects

### Juice (Juice.h / .cpp)

Game-feel effects that are not textured looks. Every effect has an F1 toggle and strength.

| Function | What it does | Why this way |
| --- | --- | --- |
| `HitStop` | Sets `HitStopTimer` (clamped, x strength). | A 40–120 ms freeze sells the weight of a hit; gameplay pauses through `GamePaused()`. |
| `Shake`, `Kick` | Trauma shake and a directional camera push (Camera). | Trauma squared keeps small hits subtle and big ones big (GDC 2016, "Juicing Your Cameras With Math"). |
| `Spark`, `Slash` | Old impact star and slash crescent. | Skipped when VFX replaces them (`VFX::Hit` / `ReplacesSlash`). |
| `Number` | Damage numbers and short floating messages, with a black comic outline. Sizes: normal 21, big 26 (weak hits, executions, heals), critical hits 32 in bright red with a thicker outline and a 2x pop (all times the Number size setting). | Screen-space ImGui text projected from the world. The outline is the text drawn in black at 8 offsets, so it reads on any floor without a special font. |
| `Debris`, `Embers`, `Dust`, `Glow`, `ClearAmbient` | Lit debris cubes (cast shadows), soft additive embers, see-through dust. | Debris and motes are drawn instanced (`instancedVS`): one draw call per batch. |
| file-private `UpdateFireflies`, `FireflyGlow` | Fireflies (up to 64, 14 by default) each hover low over a grass or clover tuft within 8 tiles of the player (`TownDecor::RandomGrassNear`; none on bare floor) and turn back toward it past 0.7 tiles: the heading drifts, the height bobs, they turn back before a wall or ore block, and respawn when too far or old. Each blinks on its own slow cycle (mostly dark, a swell to full), fades out where the fog of war hides the tile, and is drawn as an additive core and halo with the motes. The 4 brightest add a small green light. Town and caves. | The light count is capped so fireflies never crowd out torches and crystals from the 16 shader lights. |
| `BlockHit`, `NeedPick`, `BlockBreak`, `MonsterHit`, `MonsterKilled`, `PlayerHurt`, `HurtFrom`, `Heal`, `Explosion`, `LevelUp` | Event functions: game code reports what happened, Juice (and VFX) decide how it looks and sounds. | Gameplay code never builds effects itself, so effects can change without touching gameplay. |
| `Update`, `Draw`, `DrawShadow` | Updates and draws everything above, the hurt vignette and arrow, lamp dust. | |
| file-private `CreateInstancing`, `BeginBatch`, `AddInstance`, `FlushBatch`, `EndBatch`, `DrawParticles`, `DrawEffects`, `AddDoubleQuad`, `MakeTexture`, `CreateSoftTextures`, `NewMote`, `UpdateSoft`, `DrawMotes` | The batching and the soft round textures (made in code). | |

### VFX (VFX.h, VFXInternal.h, VFX.cpp, VFXRibbon.cpp, VFXParticles.cpp, VFXSword.cpp)

The textured looks. Full design notes are in player-character-and-combat.md, "VFX (its own class)".

| Function | What it does | Why this way |
| --- | --- | --- |
| `Texture`, `TexturesLoaded` | The particle-pack textures (DirectXTex, with mipmaps); a soft dot stands in for missing files. | Juice reuses them, so each file is loaded once. |
| `Impact`, `Explosion`, `BlockHit`, `BlockBreak`, `MonsterKilled`, `Heal`, `LevelUp`, `SwingTip`, `FinisherRing`, `Clear` | World effects made of sprites (384-sprite pool). `Explosion` returns false when its textures are missing, so Juice draws its fallback. | |
| `Hit`, `TestHit` | Element hit sparks at a hit point. Many hits in one update shrink each burst and only the first few flash. | Area attacks would otherwise fill the 768-particle pool and wash the screen out. |
| `Swing`, `ReplacesSlash`, `TestSwing` | The sword trail, aura, blade glow and crescents. | The sword trail is off by default (no ribbon behind the swing), and so is Juice's flat slash band; both can be turned on in F1. |
| `DrawDebugUI`, `SpriteCount`, `ParticleCount`, `DrawCalls` | The F1 VFX page and stats. | |
| internal: `DrawClock`, `Rand`, `Boost`, `On`, `Quad`, `Flush`, `Billboard`, `Lerp3` | The shared quad builder and clock. | `DrawClock` adds the part of an update drawn ahead, so ribbons move smoothly at any frame rate. The clock holds still in menus and (optionally) in hit-stop. |
| internal ribbons: `RibbonNew`, `RibbonEdge`, `RibbonCut`, `RibbonRelease`, `RibbonSetLook`, `RibbonSetLife`, `RibbonAlive`, `RibbonBegin`, `RibbonMaterial`, `DrawRibbons` | A pool of 48 two-edged ribbons x 96 points (the sword trail), smoothed with Catmull-Rom. Handles are index + generation, so a stale handle is harmless after its ribbon was reused. | One shader (`vfxRibbonPS`) draws every look from u (age) and v (across), so a new element is one function in the shader, not new textures. |
| internal particles: `NewPart`, `PartsUpdate`, `PartsBuild`, `HitBurst`, `SparkColor`, `RibbonColor` | 768 particles of ten kinds (flame, ember, spark, flash, smoke, mist, shard, arc, drop, chip). | Kinds share one struct and one update loop; each kind only changes how it moves and is drawn. |
| internal sword: `SwordUpdate`, `SwordSample`, `SwordDrawCrescents`, `SwordBuild` | Samples the blade from `Player::GetBlade` after the pose is drawn. | Sampling in Draw (not Update) puts the trail on the blade the player actually sees. |

### Sfx (Sfx.h / .cpp)

| Function | What it does | Why this way |
| --- | --- | --- |
| `Init`, `Uninit` | Loads the WAVs and makes a small pool of voices per sound. | A pool lets the same sound overlap itself (several hits in one swing). |
| `Play(id, volume, pitchVariation, pitch)` | Plays a one-shot with a random pitch. | Random pitch stops repeats from droning; the same sound is not restarted within a few ms, so an area hit on six monsters plays one hit, not six stacked. |
| `Volume`, `Enabled` | Master SFX volume and switch. | |

## Lighting and rendering

| File | Functions | Why |
| --- | --- | --- |
| Lighting | `Init`, `Uninit`, `BeginFrame`, `SetFocus`, `AddLight`, `SetLamp`, `GetLamp`, `Flash`, `Upload`, `ApplyFloorPreset`, `IsTown`, `LampLightAt`, `SetFogMap`, `FocusX/Z`, `Flicker`, `GetSettings`, `LightsRequested`, `LightsUsed` | Objects add lights during Update; `Upload` sends the 16 nearest to the player in one constant buffer (b6). Lights are re-added every frame, so nothing has to remember to remove a light. The lamp is always light 0 because it is the one that casts shadows. `Flash` lights fade out on their own. |
| ShadowMap | `Init`, `Uninit`, `BeginPass`, `MoonShadowsActive`, `LampShadowsActive`, `BeginLampFace`, `IsLampPass`, `EndPass`, `GetSettings`, `GetSRV` | Moon / sun: one 2048 map with 3x3 PCF; its box follows the player, snapped to whole texels so shadows do not shimmer. Lamp: a cube map (6 faces at 90°) for shadows in every direction. Passes are skipped when they would not show. |
| PostFX | `Init`, `Uninit`, `CreateTargets`, `ReleaseTargets`, `Active`, `FxaaReady`, `SceneTarget`, `Apply`, `Pulse`, `GetSettings` | The world draws into a 16-bit float texture so the lamp, ore and sparks can be brighter than white; `Apply` adds bloom (dual Kawase: a wide glow for few samples), tone maps, grades, vignettes, then FXAA. If a shader is missing it draws straight to the back buffer. |
| Camera | `Init`, `Update`, `Draw`, `AddShake`, `Kick`, `FocusBoss`, `GetLookPoint`, `GetViewMatrix`, `GetProjectionMatrix`, `DistanceScale`, `GetFoward`, `GetRight` | Follows the player at a fixed angle; trauma shake (noise on three axes plus roll) and a spring kick. `FocusBoss` runs the boss intro: while `BossIntroTimer` counts down (Camera counts it, not while a menu is open) the camera slides to the boss and zooms in to `kIntroZoom` (0.6 of the distance) over `kIntroSlide` (0.5 s, eased), holds, and slides back. `GetLookPoint` is the ground point it looks at: during the intro Player puts the lamp (white, `kIntroLampRgb`, at `kIntroLampBrightness` 0.7 of its brightness, radius at least `kIntroLampRadius` 4.5), the light focus and the fog-of-war sight there instead of on the player, so the boss is lit and out of the fog. | The camera is never paused, so it can run the intro while everything else is frozen. |
| MouseAim | `Update`, `Active`, `GetPoint`, `DrawMarker`, `DrawFloorCircle`, `DrawThrowPreview`, `GetSettings` | Projects the cursor onto the floor plane (y = 0). Falls back to keyboard auto-aim after a few idle seconds, so both play styles work without a setting. `DrawFloorCircle` projects a ring of floor points to the screen and draws it on ImGui's background list (no 3D mesh needed); `DrawThrowPreview` uses it for the faint reach ring, a dotted line and the pulsing landing disc. Settings `holdToAim` and `showRange` (F1 > Mouse; hold-to-aim also in Options and settings.json). |

### Shaders (shader\)

| Shader | Used for | Why |
| --- | --- | --- |
| common.hlsl | Shared constant buffers (b0–b5) | One definition for every shader. |
| unlitTextureVS / PS | 2D UI, fades, effects, ribbons (VS) | Texture x vertex colour, no lighting: effects are light, they are not lit. |
| pointLitVS / PS | The lit world: walls, floor, monsters, pickups, weapons | 16 point lights with smooth falloff, moon shadow (PCF), lamp cube shadow, fog of war (t3), emission, distance fog. Compiled with defines into the variants below. |
| characterPS, character.hlsl | The player's toon shading and rim | pointLitPS with light quantised into bands (CHARACTER_SHADING). |
| characterDitherPS, flatColorPS | The player behind walls (dither or flat), the outline colour | |
| skinnedLitVS, skinnedOutlineVS, staticOutlineVS | GPU skinning, inverted-hull outline (staticOutlineVS: the same on the held weapon) | The outline pushes vertices out along normals and draws back faces: same width from any side. |
| monsterDissolvePS | Killed monsters crumbling away | Noise threshold with a glowing edge. |
| cutoutPS | Town nature models (TownDecor) | pointLitPS with ALPHA_CUTOUT: pixels under half alpha are thrown away, the rest drawn solid, so leaf cards need no blending or sorting. |
| shadowAlphaPS | Sprite and leaf shadows | Discards transparent pixels so a sprite casts its silhouette, not its quad. |
| instancedVS | Juice debris and motes | Per-instance world matrix and colour from a second vertex buffer: one draw call for all of them. |
| postVS, post.hlsl, bloomDownPS, bloomUpPS, postCompositePS, fxaaPS | PostFX | A full-screen triangle made from the vertex id (no vertex buffer), then the bloom chain, composite and FXAA. |
| vfxRibbonPS | Every VFX ribbon and crescent | Procedural looks (steel, fire, frost, shock, venom, earth) from u, v, time and a colour: noise and ramps instead of textures. |

## UI

| File | Functions | Why |
| --- | --- | --- |
| DebugUI | `Init`, `Uninit`, `BeginFrame`, `EndFrame`, `Draw`, `Log`, `WantsKeyboard`, `WantsMouse`, `LogCount`, `LogLine` | The F1 panel and the message log. It is the only GUI allowed to change any game state directly; game code reports through `Log` (which also goes to the VS Output window). |
| GpuStats | `Init`, `Uninit`, `BeginFrame`, `EndFrame`, `Last`, `DrawUI` | F1 -> GPU stats. A pipeline statistics query counts, on the GPU, the vertices and triangles read, vertex and pixel shader runs and the triangles left after clipping; timestamp queries give the GPU time in ms. `Manager::Draw` brackets the whole frame (shadow passes, scene, post FX) and stops before the F1 panel. Results are read from a ring of 4 query sets with DONOTFLUSH, a few frames late, so the CPU never waits for the GPU. The queries only run while the panel is drawn (some drivers slow down while counting), so normal play pays nothing. Also shows the graphics card, video memory used (IDXGIAdapter3) and the process's RAM, peaks and 120-frame graphs. The "Triangle view" checkbox (or F2) draws the 3D scene as wireframe: `Renderer::BeginScenePass` / `EndScenePass` (called by `Manager::Draw` after the shadow maps and before post FX) switch the default rasterizer state to a wireframe one, and `Renderer::Raster(state)` gives any state the scene sets itself (no-cull, cull-front outlines) a wireframe twin with the same culling. Shadows, post FX, 2D and the UI stay solid. |
| Hud | `Init`, `Update` | The top-left status panel, 470 px wide on a parchment sheet, each piece on its own paper tag (`UiTheme::Tag`), the second item of each row starting at x 90: class, HP bar, potions; the bag strip, round parchment slots (`UiTheme::Slot`, 26 px) with the item's icon from `Pickups::DrawIcon` and its count, wrapped to the panel; floor, pickaxe, weapon, Atk / Mine / Armor; level, the thin dashed red XP trail (`XpTrail`), the XP numbers; the skill bar; owned cards as tags in their rarity colour. The log (bottom left) is up to 4 paper notes (`UiTheme::Note`), fading with age; the key help (bottom right) is on a parchment sheet (ImGui, no input focus). With the Cave Map upgrade, a map of the seen tiles in the top-right corner under Options (dungeon floors only), styled per theme: stone in the cave, moss, tree tops and fireflies in the forest. | The boss bar: while the floor 5 witch is awake (`Monsters::GetBoss`), her name and HP at the bottom centre, just above the weapon-skill button (40% of the screen wide, at most 480 px); during the boss intro, the WARNING banner (`DrawBossWarning`: a dark band on a diagonal (`kWarnAngle`, about 12 degrees) across the lower part of the screen (`kWarnY` 0.78, centre height, so it never crosses the zoomed-in boss) with hazard tape from the VFX pattern pack's stripes `pattern_024` scrolling on its edges, a pulsing red WARNING outlined in black between two "!" signs cut from `pattern_083`, and her name; it slides in from the left (`kWarnIn` 0.5 s), holds, then splits along its middle, the top half sliding out left and the bottom half right (`kWarnOut0`-`kWarnOut1`, 1.6-2.0 s), leaving the boss on her own until the camera returns. ImGui draws text and images axis-aligned, so each half is drawn flat and its vertices turned about the centre (`RotateFrom`); the two black-and-white patterns are loaded by `LoadMask` as white with alpha = brightness so ImGui can tint them); the Cave Map hides the arena's stairs until they open.
| Prompts | `Init`, `Update`, `RequestRestart`; private `Descend`, `RestartRun`, `DrawStairs`, `DrawRestart`, `DrawDeath`, `StartTutorial`, `EndTutorial`, `UpdateTutorial`, `DrawTutorialAsk`, `DrawTutorialControls`, `DrawTutorialPanel`, `DrawTutorialDone` | Stairs, restart and death prompts; one open at a time, card picks first. Every run starts in the town with "Tutorial: Play / Skip". Play places copper ore and slimes in the town, takes the lantern away (`Player::SetHasLantern(false)`) and walks through the steps: controls, move, fight (gel), mine (copper), craft the Old Lantern, then the gate. Options -> Skip tutorial restarts the run like Restart run (same class, a fresh town, Level 1, no cards, an empty bag); a one-time flag stops the new town asking again, and it is not recorded as a run. So played or skipped, the dungeon starts with the Old Lantern. |
| OptionsMenu | `Options`, `ApplyOptions`, `UiScale`; `SetTitleMode`, `Show` (the title menu), `Init`, `Update`, `Uninit`; private `Open`, `Close`, `DrawMenu`, `DrawButton`; namespace `UiTheme`: `Apply`, `WindowFrame`, `Parchment`, `ItemFrame`, `Tag`, `Note`, `Slot`, `OutlinedText`, `Title`, `Ink`, `Button` | The player's options, saved apart from the F1 tuning so neither overwrites the other. `ApplyOptions` pushes values into Lighting, ShadowMap, Camera, Juice, Elements and ImGui. `UiTheme` is the game's UI style, Treasure Map (it replaced Comic Noir in Dec 2026): parchment sheets with torn edges, dark brown ink, see-through buttons with a dashed red border, and red accents (`Apply` sets the ImGui style once in `DebugUI::Init`; its `WindowBg` is clear and `WindowBorderSize` 0, so a game window's only background is its sheet). `Parchment` draws the sheet: the mock-up's torn outline (19 points, each edge point nudged in a few pixels, scaled, so big windows are no more torn than small ones) and rings of the same outline 26, 14, 7 and 3 px inside it, coloured from cream parchment in the middle through tan to burnt brown on the edge, as one mesh with per-vertex colours. `WindowFrame(alpha)`, called right after `ImGui::Begin`, draws it on the window's draw list reaching 6 px past the window, so the torn edge never touches the contents (the HUD map draws its own frame instead). `Tag` is a paper label as an ImGui item, `Note` a paper note with a thin brown border that can fade (the log), `Slot` a round parchment slot (tan rim to cream middle, brown border); `ItemFrame` puts a paper ring around a bar; `OutlinedText` and `Title` draw deep red text on a cream outline; `Button` is the game's button: see-through (a faint red tint on hover), deep red text and a dashed red border (deeper red on hover) (the F1 and VFX tool panels keep plain ImGui buttons); `Ink` darkens a text colour (rarity, element, ore colours, which were picked for dark panels) to read on parchment while keeping its hue. The HUD's XP bar is a thin dashed red trail, bag slots are round parchment slots, and the HP bars (HUD, boss, over monsters) are red on tan with a brown border. The F1 panel and the ImGui demo swap the plain dark style back in while they draw. |
| Text | `Tr`, `CurrentLanguage`, `SetLanguage`, `ToggleLanguage`, `LoadTranslations`, `LanguageButtonLabel` | See "Patterns". |
| SaveData | `Load`, `Settings`, `Records`, `SaveSettings`, `RecordFloor`, `RecordRunEnd`, `Folder`, `LastStatus`, `ResetRecords` | Small hand-written JSON in save\ in the game's folder (the working folder, next to asset\ and cache\; ignored by git). The first time it copies the saves over from the old %LOCALAPPDATA%\Deepvein, and it falls back to that folder when the game folder is read-only. Writes go to a .tmp file that is then swapped in, so a crash never leaves a broken file; a bad file is renamed .bak and replaced with defaults. |
| GameState.h | `CardPickOpen`, `PromptOpen`, `CraftMenuOpen`, `OptionsOpen`, `HitStopTimer`, `BossIntroTimer`, `MenuOpen`, `GamePaused`, `CurrentRun` | Function-local statics: shared flags with no globals file and no initialisation-order problems. |

## Data tables

All game numbers live in headers as `static const` arrays indexed by an enum, so tuning or adding a row never touches if-statements.

| File | Rows |
| --- | --- |
| ClassData.h | The 4 classes (HP, speed, base attack, skill, trait); `SelectedClass()` |
| WeaponData.h | 15 weapons, families, class locks, `StarterWeapon`, `ClassCanUse` |
| MonsterData.h | 7 monster types, stats, weaknesses; `kMonsterArt`: which sheet (Lantern Depths or Chom Bombs) and row each type uses, feet line, recolour (up to two hue bands, `HueBand`), size in tiles, hover height, splat colour, frame times |
| CardData.h | 22 level-up cards, rarity names and colours |
| CraftData.h | Pickaxe, armor and lamp tiers, item and upgrade recipes |
| MaterialData.h | Everything that fits in the bag, stack sizes, costs, drop tables |
| OreData.h | Ore grades, drops, colours |
| ElementData.h | The 5 elements, colours, default status numbers |
| CharacterData.h | See "Models and animation" |

## Cleanup log (Dec 3, 2026)

- Removed the unused template classes Explosion, Particle, Box, Tree, field and Collision, their files, their project entries and the assets only they used (asset\model\Box\, bill\_board\tora.png, tree.png, particle.png, texture\Explosion.png, Audio\bgm.wav).
- Player: removed the Tree and Box collision loops (no Tree or Box ever existed), the spinning `m_Child` object, the never-played jump sound (its file did not exist), `m_Ground`, `m_Hit` and other unused members.
- The template's unused litTextureVS / PS shaders removed.
- `Camera::CheckView` (replaced by Culling) and the never-defined `Invoke()` declaration removed; `Shadow` no longer redeclares the GameObject position, rotation and scale.
- `GameObject` got a virtual destructor (fixes a leak on every scene change).
- Shared helpers moved into Util.h (`SafeRelease`, `Rgb`, `PackRgb`, `Lighten`) and `Lighting::LampLightAt`, instead of copies in six files.
- `Player::WeaponMatrix` shared by `DrawWeapons` and `GetBlade`.
- `Crafting::Draw(Player&)` renamed `DrawMenu` so it no longer hides `GameObject::Draw`.
- VFX: hit bursts shrink in crowds (F1 > VFX > Hit sparks). Bolt and Sword Wave trails removed (not needed); ribbons now only draw the sword trail. The sword trail and Juice's slash band are now off by default (no swing ribbon).
- Unused variables and shadowed names fixed; stale comments updated.

Still open: `Player::m_BlocksBroken` and `m_KilledBy` are recorded but no screen shows them yet (meant for the death screen).
