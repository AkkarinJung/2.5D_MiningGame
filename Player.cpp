#include "main.h"
#include "renderer.h"
#include "Player.h"
//#include "modelRenderer.h"
#include "animationModel.h"
#include "input.h"

#include "Manager.h"
#include "Camera.h"
#include "DebugUI.h"

#include "Monsters.h"
#include "Projectiles.h"
#include "Pickups.h"
#include "Cards.h"
#include "GameState.h"
#include "Text.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include "Juice.h"
#include "VFX.h"
#include "Shadow.h"

#include "TileMap.h"
#include "OreData.h"
#include "CraftData.h"
#include "Crafting.h"
#include "ElementData.h"
#include "Elements.h"
#include "MouseAim.h"

#include "ModelCache.h"
#include "Sfx.h"
#include "CharacterData.h"
#include "modelRenderer.h"
#include <random>
#include <vector>
#include <cstdio>

// The player's model and clips come from the class's row in CharacterData.h (P4 template).
// Init loads them; LoadAssets imports the same files ahead of time on the loading screen's
// thread, so Init only has to take them (ModelCache).
namespace
{
    const ClipFile* g_Clips = kMinerClips;      // the current class's clips (set in Init)
    float g_RunClipSpeed = 0.85f;               // and how fast its run clip's feet move

    // Impact feel (P2, tune here): only when the swing actually hit a monster
    const float kHitStopNormal = 0.04f;     // seconds of freeze on an ordinary hit
    const float kHitStopBig = 0.08f;        // crit or kill
    const float kHitStopFinisher = 0.10f;   // last combo swing (the finisher)
    const float kKickNormal = 0.07f;        // camera push along the swing, tiles
    const float kKickFinisher = 0.14f;
    const float kHeavySwing = 0.65f;        // swings this slow (seconds) use the heavy whoosh

    // Attack feel (tune here)
    const float kStartupShare = 0.3f;       // wind-up takes this share of the swing time...
    const float kStartupMin = 0.08f;        // ...but at least this (seconds)
    const float kStartupMax = 0.16f;        // ...and at most this: the hit never feels late
    const float kComboWindow = 0.6f;        // seconds after a swing ends in which the next continues the combo
    const float kBufferTime = 0.15f;        // a press this early is kept until the cooldown ends
    const float kIntroLampRadius = 4.5f;    // boss intro: the lamp at the boss reaches at least this far
    const uint32_t kIntroLampRgb = 0xffffff;    // boss intro: a plain white light on her
    const float kIntroLampBrightness = 0.7f;    // boss intro: x the normal lamp brightness
    const float kComboFinisherDamage = 1.2f;    // last combo swing (the finisher)
    const float kThrustArc = 0.55f;             // a stab's hit area: about 30 degrees wide...
    const float kThrustReach = 1.3f;            // ...and 30% longer than the slash
    const float kAttackMoveScale = 0.55f;   // walk speed during the wind-up (the swing plants the feet)
    // Run clip playback follows the player's speed (CharacterDef::runClipSpeed), clamped, so
    // the feet slide less. The walk clip used now is slow (about 0.85 tiles/s at 1x); an
    // in-place run clip would be about 2.5-3.
    const float kRunPlaybackMin = 0.8f, kRunPlaybackMax = 2.0f;
    const float kLegBlendTime = 0.12f;      // P4: seconds for the legs to take over / hand back

    float RunPlayback(float speed)
    {
        return std::max(kRunPlaybackMin, std::min(kRunPlaybackMax, speed / g_RunClipSpeed));
    }
    float Smooth(float t) { t = std::max(0.0f, std::min(1.0f, t)); return t * t * (3.0f - 2.0f * t); }

    // P5: a compiled shader file, or false if it is missing (the effect is then skipped)
    bool ReadShader(const char* fileName, std::vector<char>& code)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, fileName, "rb") != 0 || !f)
            return false;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        code.resize(size > 0 ? (size_t)size : 0);
        const bool ok = size > 0 && fread(code.data(), 1, code.size(), f) == code.size();
        fclose(f);
        return ok;
    }
}
static_assert((int)WeaponMesh::Count == 9, "Player::m_WeaponModel has one slot per WeaponMesh");

void Player::LoadAssets()
{
    const CharacterDef& ch = CharacterTable()[(int)SelectedClass()];
    ModelCache::Preload(ch.model, ModelCache::kModelFlags);
    for (int i = 0; i < ClipCount; i++)
        ModelCache::Preload(ch.clips[i].file, ModelCache::kAnimationFlags);
    // The model's embedded textures (the Warrior has 50) and the held weapon meshes: decoded and
    // created here, so Player::Init after the fade only picks them up (no long black screen)
    ModelCache::PreloadTextures(ch.model);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);      // the weapons' texture files load through WIC
    for (int i = 0; i < (int)WeaponMesh::Count; i++)
        if (const char* file = WeaponMeshTable()[i].file)
            ModelRenderer::Preload(file, false);        // as Player::Init loads them
    CoUninitialize();
}

void Player::Init()
{
    // Class stats (chosen on the class select screen)
    m_Class = SelectedClass();
    const ClassDef& cls = kClass[(int)m_Class];
    m_MaxHp = m_Hp = cls.hp;
    m_Speed = cls.speed;
    m_Attack = cls.attack;
    m_MinePower = cls.mining;
    m_InvincibleTime = cls.invincibility;
    m_Crit = cls.crit;
    m_ExtraOre = cls.extraOre;

    // C5: start owning and holding the class weapon
    for (bool& owned : m_OwnedWeapons)
        owned = false;
    const WeaponId starter = StarterWeapon((int)m_Class);
    GiveWeapon(starter);
    m_Weapon = starter;
    m_AttackRate = kWeapon[(int)starter].cooldown;
    m_AttackRange = kWeapon[(int)starter].range;
    m_AttackArc = kWeapon[(int)starter].arc;

    m_Bag.Clear();
    m_Bag.Add(MatId::Potion, 1);        // every run starts with one potion
    m_Vein.clear();
    m_Vein.reserve(32);

    m_Layer = 1;
    m_Position = { 0.0f, 0.0f, 0.0f };
    m_Scale = { 1.0f, 1.0f, 1.0f };     // the model scales itself: see SetTargetHeight below


    //ModelRenderer* m_ModelRenderer = AddGameComponent<ModelRenderer>(this);
    //m_ModelRenderer->Load("asset\\model\\player.obj");
    m_AnimationModel = AddGameComponent<AnimationModel>(this);
    // P4: the class's model, clips and held weapons from CharacterData.h
    const CharacterDef& ch = CharacterTable()[(int)m_Class];
    g_Clips = ch.clips;
    g_RunClipSpeed = std::max(0.1f, ch.runClipSpeed);
    if (ch.hair)
        m_AnimationModel->SetHair(HairSetup());     // long hair swings (defaults fit the Miner's model)
    m_AnimationModel->Load(ch.model);
    m_AnimationModel->SetRootPitch(ch.rootPitch);   // a rig exported lying down stands up
    m_AnimationModel->SetHairSwing(ch.hairSwing);   // per character share of the hair swing
    m_AnimationModel->SetTargetHeight(ch.height);   // player height in world units, any model

    for (int i = 0; i < ClipCount; i++)
    {
        m_AnimationModel->LoadAnimation(g_Clips[i].file, g_Clips[i].name);
        m_AnimationModel->SetLoop(g_Clips[i].name, g_Clips[i].loop);
        m_AnimationModel->SetClipHipsTurn(g_Clips[i].name, g_Clips[i].hipsTurn);   // another rig's clip on a lying rig
    }
    for (int i = 0; i < (int)WeaponMesh::Count; i++)
    {
        m_WeaponModel[i] = nullptr;
        if (const char* file = WeaponMeshTable()[i].file)
        {
            m_WeaponModel[i] = new ModelRenderer(this);     // not a component: drawn on the hand by DrawWeapons
            m_WeaponModel[i]->Load(file, false);    // ordinary UVs (Tripo / Blender atlas)
        }
    }
    m_LegClip = ClipRun;
    m_LegTime = 0.0f;
    m_LegSpeed = 1.0f;
    m_LegWeight = 0.0f;
    m_SnapTurn = true;

    m_AnimClip = m_NextClip = ClipIdle;
    m_AnimTime = m_NextAnimTime = 0.0f;
    m_AnimSpeed = m_NextAnimSpeed = 1.0f;
    m_Blend = 1.0f;
    m_Action = Action::None;
    m_ActionClip = -1;
    m_HitPending = false;
    m_Combo = 0;
    m_ComboTimer = m_AttackBuffer = 0.0f;

    // シェーダー読込
    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout,
        "shader\\pointLitVS.cso");

    Renderer::CreatePixelShader(&m_PixelShader,
        "shader\\pointLitPS.cso");

    // P5 character shading (each part is skipped if its shader file is missing)
    {
        ID3D11Device* device = Renderer::GetDevice();
        std::vector<char> code;
        m_CharacterPS = nullptr; m_FlatPS = nullptr; m_OutlineVS = nullptr; m_DitherPS = nullptr; m_WeaponOutlineVS = nullptr;
        if (ReadShader("shader\\characterDitherPS.cso", code))
            device->CreatePixelShader(code.data(), code.size(), nullptr, &m_DitherPS);
        if (ReadShader("shader\\characterPS.cso", code))
            device->CreatePixelShader(code.data(), code.size(), nullptr, &m_CharacterPS);
        if (ReadShader("shader\\flatColorPS.cso", code))
            device->CreatePixelShader(code.data(), code.size(), nullptr, &m_FlatPS);
        if (ReadShader("shader\\skinnedOutlineVS.cso", code))
            device->CreateVertexShader(code.data(), code.size(), nullptr, &m_OutlineVS);
        if (ReadShader("shader\\staticOutlineVS.cso", code))
            device->CreateVertexShader(code.data(), code.size(), nullptr, &m_WeaponOutlineVS);

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(float) * 20;     // CharacterBuffer: 5 float4
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        device->CreateBuffer(&bd, nullptr, &m_CharacterBuffer);

        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_FRONT;
        rs.DepthClipEnable = TRUE;
        device->CreateRasterizerState(&rs, &m_CullFront);

        // Silhouette step 1: depth EQUAL (the player is what is visible there) -> stencil 1
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable = TRUE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc = D3D11_COMPARISON_EQUAL;
        ds.StencilEnable = TRUE;
        ds.StencilReadMask = ds.StencilWriteMask = 0xff;
        ds.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        ds.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
        ds.FrontFace.StencilFailOp = ds.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        ds.BackFace = ds.FrontFace;
        device->CreateDepthStencilState(&ds, &m_StencilWrite);

        // Step 2: only where something is in front (depth GREATER) and the player itself is not
        // visible there (stencil != 1), so it never tints the player's own arms or body
        ds.DepthFunc = D3D11_COMPARISON_GREATER;
        ds.FrontFace.StencilFunc = D3D11_COMPARISON_NOT_EQUAL;
        ds.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
        ds.BackFace = ds.FrontFace;
        device->CreateDepthStencilState(&ds, &m_BehindWalls);
    }

    m_Shadow = Manager::AddGameObj<Shadow>();
    m_Shadow->SetScale({ 0.4f, 0.4f, 0.4f });
}

void Player::Uninit()
{
    m_VertexLayout->Release();
    m_VertexShader->Release();
    m_PixelShader->Release();
    auto release = [](auto*& p) { if (p) { p->Release(); p = nullptr; } };
    release(m_CharacterPS);
    release(m_FlatPS);
    release(m_DitherPS);
    release(m_OutlineVS);
    release(m_WeaponOutlineVS);
    release(m_CharacterBuffer);
    release(m_CullFront);
    release(m_StencilWrite);
    release(m_BehindWalls);
    for (ModelRenderer*& model : m_WeaponModel)
    {
        delete model;       // the mesh itself stays in ModelRenderer's pool
        model = nullptr;
    }

    GameObject::Uninit();
}

void Player::Update()
{
    m_AnimAdvanced = false;

    // Mouse aim: where the cursor meets the floor, and the ring that marks it (also while paused)
    MouseAim::Update(m_Position.x, m_Position.z);
    MouseAim::DrawMarker();

    // The melee reach ring (VFX): how far the swing goes, the part it covers lit up. Points where
    // the swing goes now, else where the next one would (the cursor, the right stick or facing).
    if (!IsDead() && !MenuOpen() && !GetWeaponDef().bolt)
    {
        float angle = atan2f(m_Facing.z, m_Facing.x);
        float mx = 0.0f, mz = 0.0f;
        if (m_Action == Action::Attack || m_Action == Action::Mine)
            angle = m_AttackAngle;
        else if (MouseAim::Active() && MouseAim::GetPoint(mx, mz))
        {
            const float dx = mx - m_Position.x, dz = mz - m_Position.z;
            if (dx * dx + dz * dz > 0.0025f)
                angle = atan2f(dz, dx);
        }
        VFX::ReachRing(m_Position.x, m_Position.z, HitReach(), HitArc(), angle, GetWeaponDef().elem);
    }

    // Lamp (M7): the light the player carries, with a slight flicker. Added before the
    // pause check so the dungeon stays lit while a card pick or prompt is open.
    {
        const Lighting::Settings& ls = Lighting::GetSettings();
        Lighting::SetFocus(m_Position.x, m_Position.z);
        // P5b lamp sway: a damped spring pulls the lamp after the player, so it lags when you
        // start running and swings past when you stop (shadows sway with it). Not while paused.
        const Juice::Settings& js = Juice::GetSettings();
        float lampX = m_Position.x, lampZ = m_Position.z, lampY = 1.7f;
        if (js.lampSway && js.lampSwayStrength > 0.0f)
        {
            const float ox = m_LampX - m_Position.x, oz = m_LampZ - m_Position.z;
            if (!m_LampReady || ox * ox + oz * oz > 4.0f)         // first frame or a teleport: snap
            {
                m_LampX = m_Position.x; m_LampZ = m_Position.z;
                m_LampVX = m_LampVZ = 0.0f;
                m_LampReady = true;
            }
            else if (!GamePaused())
            {
                const float dtl = 1.0f / 60.0f, k = 70.0f, c = 7.0f;   // stiffness, damping (a little bounce)
                m_LampVX += (-k * ox - c * m_LampVX) * dtl;
                m_LampVZ += (-k * oz - c * m_LampVZ) * dtl;
                m_LampX += m_LampVX * dtl;
                m_LampZ += m_LampVZ * dtl;
            }
            const float maxLag = 0.35f;
            float lx = (m_LampX - m_Position.x) * js.lampSwayStrength, lz = (m_LampZ - m_Position.z) * js.lampSwayStrength;
            const float lag = sqrtf(lx * lx + lz * lz);
            if (lag > maxLag)
            {
                lx *= maxLag / lag;
                lz *= maxLag / lag;
            }
            // plus a slow idle sway, as if the lamp hangs from the hand
            static float s_SwayTime = 0.0f;
            s_SwayTime += 1.0f / 60.0f;
            lampX += lx + sinf(s_SwayTime * 1.7f) * 0.03f * js.lampSwayStrength;
            lampZ += lz + cosf(s_SwayTime * 1.3f) * 0.03f * js.lampSwayStrength;
            lampY -= std::min(0.08f, lag * 0.25f);                // swinging out dips it a touch
        }
        else
            m_LampReady = false;
        if (!Lighting::IsTown() && m_HasLantern)    // daylight in the town (floor 0): lamp off, no lamp shadows
            Lighting::SetLamp(lampX, lampY, lampZ, ls.lampRadius + m_LampBonus, kLampLight[m_LampTier].rgb,
                ls.lampIntensity * kLampLight[m_LampTier].brightness * Lighting::Flicker(0.0f));   // light 0, casts shadows

        // Fog of war: you see a little further than your lamp reaches (lamp radius + 2)
        TileMap* map = Manager::GetGameObj<TileMap>();
        const Camera* camera = Manager::GetGameObj<Camera>();
        if (BossIntroTimer() > 0.0f && camera)
        {
            // Boss intro: the lamp and the sight travel with the camera to the boss and back, so
            // she and the ground around her are lit and out of the fog while the camera is on her
            const Vector3 look = camera->GetLookPoint();
            const float radius = std::max(ls.lampRadius + m_LampBonus, kIntroLampRadius);
            Lighting::SetFocus(look.x, look.z);
            Lighting::SetLamp(look.x, 1.7f, look.z, radius, kIntroLampRgb, ls.lampIntensity * kIntroLampBrightness);
            if (map)
                map->UpdateVisibility(look.x, look.z, radius + ls.viewExtra);
        }
        else if (map)
            map->UpdateVisibility(m_Position.x, m_Position.z, ls.lampRadius + m_LampBonus + ls.viewExtra);
    }

    // Presses made during a hit-stop freeze would be lost (key triggers last one update and
    // the update below is skipped), so keep them and act on them as soon as the freeze ends
    if (HitStopTimer() > 0.0f && !MenuOpen())
    {
        if (Input::GetKeyTrigger('J') || Input::GetKeyTrigger(VK_SPACE) || Input::GetKeyTrigger(VK_LBUTTON))
            m_AttackBuffer = kBufferTime;
        if (Input::GetKeyTrigger('K') || Input::GetKeyTrigger(VK_SHIFT) || Input::GetKeyTrigger(VK_RBUTTON))
            m_SkillBuffer = kBufferTime;
    }

    // A throw being aimed: its circles show during hit-stop too (a menu cancels it)
    DrawAimPreview();

    if (GamePaused())
        return;     // card pick open: freeze in place

    float dt = 1.0 / 60.0f;

    switch (m_State)
    {
    case Player::STATE_GROUND:
        UpdateGround();
        break;
    case Player::STATE_ATTACK:
        UpdateAttack();
        break;
    default:
        break;
    }

    m_AttackCooldown -= dt;
    m_ComboTimer -= dt;
    m_AttackBuffer -= dt;
    m_SkillBuffer -= dt;
    m_Invincible -= dt;
    m_HurtFlash -= dt;
    m_SkillTimer -= dt;
    UpdateVein(dt);                     // C6: Earth vein breaks

    if (m_TwinTimer > 0.0f)
    {
        m_TwinTimer -= dt;
        if (m_TwinTimer <= 0.0f && !IsDead())
            DoAttack(m_AttackAngle, 1.0f);  // Twin Strike: the second attack, 0.1 s after the hit
    }

    // Face the last move direction. P4: the model turns toward it (about 20 rad/s, so a
    // full about-face takes 0.15 s) instead of snapping; attacks snap so the swing faces the aim.
    {
        const float target = atan2f(m_Facing.x, m_Facing.z);
        const CharacterSettings& cs = GetCharacterSettings();
        if (!cs.smoothTurn || m_SnapTurn || m_DashTime > 0.0f)
            m_TurnAngle = target;
        else
        {
            const float diff = atan2f(sinf(target - m_TurnAngle), cosf(target - m_TurnAngle));   // the short way round
            const float maxStep = cs.turnSpeed * dt;
            m_TurnAngle += std::max(-maxStep, std::min(maxStep, diff));
            m_TurnAngle = atan2f(sinf(m_TurnAngle), cosf(m_TurnAngle));
        }
        m_SnapTurn = false;
        m_Rotation.y = m_TurnAngle;
    }

    m_Velocity.y += -98.0f * dt;

    m_Velocity.x += -m_Velocity.x * 5.0f * dt;
    m_Velocity.z += -m_Velocity.z * 5.0f * dt;


    TileMap* map = Manager::GetGameObj<TileMap>();
    if (m_DashTime > 0.0f && map)
    {
        // Dashes (Shadow Dash, Lunge, Blizzard Step): m_DashSpeed tiles/s in 4 substeps,
        // cutting (or, for Blizzard Step, freezing) every monster passed once
        m_DashTime -= dt;
        Monsters* monsters = Manager::GetGameObj<Monsters>();
        const float step = m_DashSpeed * dt / 4.0f;
        for (int s = 0; s < 4; s++)
        {
            Vector3 move(cosf(m_DashAngle) * step, 0.0f, sinf(m_DashAngle) * step);
            map->MoveAndSlide(m_Position, move, 1.0f, 0.3f);
            if (!monsters)
                continue;
            if (m_DashFreeze > 0.0f)
                monsters->FreezeOnce(m_Position.x, m_Position.z, 0.8f, m_DashId, m_DashFreeze);
            else
                monsters->HitAlongDash(m_Position.x, m_Position.z, m_DashDamage, m_DashId);
        }
        if (m_Class == PlayerClass::Rogue && m_DashFreeze <= 0.0f)
            VFX::ShadowTrail(m_Position.x, m_Position.z, m_DashAngle);     // Shadow Dash afterimages
        m_Velocity.x = m_Velocity.z = 0.0f;
    }
    else if (map)
        map->MoveAndSlide(m_Position, m_Velocity, dt, 0.3f);   // 0.3 = player half-width in tiles
    else
        m_Position += m_Velocity * dt;

    const float height = 0.0f;   // flat dungeon floor

    if (m_Position.y < height)
    {
        m_Position.y = height;
        m_Velocity.y = 0.0f;
    }

    Vector3 shadowPos = m_Position;
    shadowPos.y = 0.01f;
    m_Shadow->SetPosition(shadowPos);

    if (!m_HitStop)
    {
        m_AnimAdvanced = true;
        m_AnimTime += dt * m_AnimSpeed;
        m_NextAnimTime += dt * m_NextAnimSpeed;
        m_LegTime += dt * m_LegSpeed;
        m_Blend = std::min(1.0f, m_Blend + m_BlendRate);
    }
    UpdateAction();                     // the swing's hit moment lands here

    GameObject::Update();
}

void Player::UpdateGround()
{
    const float dt = 1.0f / 60.0f;

    if (IsDead())
        return;     // no moving or swinging once HP hits 0

    Camera* camera = Manager::GetGameObj<Camera>();
    Vector3 forward = camera->GetFoward();
    Vector3 right = camera->GetRight();
    forward.y = 0.0f;
    forward.normalize();
    right.y = 0.0f;
    right.normalize();

    Vector3 input(0.0f, 0.0f, 0.0f);
    if (Input::GetKeyPress('D')) input += right;
    if (Input::GetKeyPress('A')) input -= right;
    if (Input::GetKeyPress('W')) input += forward;
    if (Input::GetKeyPress('S')) input -= forward;
    // the controller's left stick: any direction, and a light push walks slower
    input += right * Input::PadLX();
    input += forward * Input::PadLY();

    const float length = VectorMag(input);
    const bool move = length > 0.0f;
    if (move)
    {
        if (length > 1.0f)
            input /= length;                    // diagonals are not faster (a stick below 1 keeps its speed)
        const float scale = m_HitPending ? kAttackMoveScale : 1.0f;   // the wind-up plants the feet
        m_Velocity += input * (m_Speed * scale * 5.0f * dt);   // friction is 5/s, so top speed = m_Speed
        if (!m_HitPending)
            m_Facing = input / VectorMag(input);    // during a wind-up the model keeps facing the swing
    }

    // Facing: the move direction. While an attack is playing with mouse aim, face the cursor
    // instead (you can walk backwards while swinging); when the attack ends, back to the move direction.
    float mouseX, mouseZ;
    if (m_State == STATE_ATTACK && !m_HitPending && MouseAim::Active() && MouseAim::GetPoint(mouseX, mouseZ) && m_DashTime <= 0.0f)
    {
        const float dx = mouseX - m_Position.x, dz = mouseZ - m_Position.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d > 0.05f)
            m_Facing = Vector3(dx / d, 0.0f, dz / d);
    }

    // Idle / run whenever no action clip is playing. The run clip follows the player's speed.
    if (m_Action == Action::None)
    {
        if (move)
        {
            const float speed = sqrtf(m_Velocity.x * m_Velocity.x + m_Velocity.z * m_Velocity.z);
            SetAnimation(ClipRun, RunPlayback(speed));
        }
        else
            SetAnimation(ClipIdle);
    }

    if (Input::GetKeyTrigger('Q'))
        DrinkPotion();
    UpdateThrowAim();                   // C3 bombs (E) and Dynamite: hold to aim, release to throw
    if (Input::GetKeyTrigger('F'))
        PlaceTorch();                   // C3: crafted torches

    // Hold J or Space to attack; the cooldown sets the pace
    // Hold left click too (clicks on ImGui windows never count: see Input)
    // A press shortly before the cooldown ends is buffered, so quick tapping never drops a swing.
    if (Input::GetKeyTrigger('J') || Input::GetKeyTrigger(VK_SPACE) || Input::GetKeyTrigger(VK_LBUTTON))
        m_AttackBuffer = kBufferTime;
    const bool attackHeld = Input::GetKeyPress('J') || Input::GetKeyPress(VK_SPACE) || Input::GetKeyPress(VK_LBUTTON);
    if ((attackHeld || m_AttackBuffer > 0.0f) && m_AttackCooldown <= 0.0f && m_DashTime <= 0.0f)
    {
        m_AttackBuffer = 0.0f;
        m_State = STATE_ATTACK;
        m_StateTime = 0.0f;
        m_AttackCooldown = m_AttackRate / m_AttackSpeed;   // Quick Hands
        StartAttack();
    }

    // K or Shift: class skill (the Miner's Dynamite is aimed in UpdateThrowAim)
    const bool aimsSkill = m_Class == PlayerClass::Miner && MouseAim::GetSettings().holdToAim;
    if (!aimsSkill && (Input::GetKeyTrigger('K') || Input::GetKeyTrigger(VK_SHIFT) || Input::GetKeyTrigger(VK_RBUTTON) ||
         m_SkillBuffer > 0.0f) && m_SkillTimer <= 0.0f && m_DashTime <= 0.0f)
    {
        m_SkillBuffer = 0.0f;
        UseSkill();
    }

    // P4 lower-body layer: moving while an action plays, the legs keep running (the action
    // clips are whole-body and would otherwise slide the feet). It starts in step with the
    // run that was playing, and hands back in step when the action ends (SetAnimation).
    const bool legs = GetCharacterSettings().legLayer && m_Action != Action::None && move;
    if (legs)
    {
        if (m_LegWeight <= 0.01f)
            m_LegTime = (m_AnimClip == ClipRun) ? m_AnimTime : 0.0f;
        m_LegClip = ClipRun;
        m_LegSpeed = RunPlayback(sqrtf(m_Velocity.x * m_Velocity.x + m_Velocity.z * m_Velocity.z));
    }
    m_LegWeight = std::max(0.0f, std::min(1.0f, m_LegWeight + (legs ? dt : -dt) / kLegBlendTime));
}

void Player::UpdateAttack()
{
    const float dt = 1.0f / 60.0f;

    UpdateGround();             // you can still walk while swinging (the action plays the clip)

    m_StateTime += dt;
    if (m_StateTime >= m_AttackRate / m_AttackSpeed)
        m_State = STATE_GROUND;
}

void Player::Draw()
{
    // P3: i-frames show as a soft glow pulse, so the player never vanishes mid-fight. The old
    // blink is still in the F1 Juice panel.
    const bool blink = Juice::GetSettings().hurtBlink;
    if (blink && m_Invincible > 0.0f && m_DashTime <= 0.0f && !IsDead() && ((int)(m_Invincible * 14.0f) % 2) == 1)
        return;

    // Hurt flash: full red-white for 0.05 s, fading over the next 0.1 s; else the i-frame pulse
    float glow[3] = { 0.0f, 0.0f, 0.0f };
    if (m_HurtFlash > 0.0f)
    {
        const float f = std::min(1.0f, m_HurtFlash / 0.1f);
        glow[0] = 1.0f * f; glow[1] = 0.32f * f; glow[2] = 0.28f * f;
    }
    else if (!blink && m_Invincible > 0.0f && m_DashTime <= 0.0f && !IsDead())
    {
        const float pulse = 0.16f * (0.5f + 0.5f * sinf(m_Invincible * 28.0f));
        glow[0] = pulse * 1.1f; glow[1] = pulse; glow[2] = pulse * 0.9f;
    }
    m_AnimationModel->SetEmission(glow[0], glow[1], glow[2]);

    // 入力レイアウト設定
    Renderer::GetDeviceContext()->IASetInputLayout(m_VertexLayout);

    // シェーダ設定
    Renderer::GetDeviceContext()->VSSetShader(m_VertexShader, NULL, 0);
    Renderer::GetDeviceContext()->PSSetShader(m_PixelShader, NULL, 0);

    // P5: rim light, minimum light and outline constants (b9)
    const CharacterSettings& cs = GetCharacterSettings();
    const float outlineColor[4] = { 0.05f, 0.035f, 0.04f, 1.0f };
    UploadCharacterBuffer(outlineColor);
    if (m_CharacterPS)
        Renderer::GetDeviceContext()->PSSetShader(m_CharacterPS, NULL, 0);

    // Smooth drawing between updates: move each clip on by the part of an update that has passed
    const float between = m_AnimAdvanced ? Manager::GetRenderAlpha() : 0.0f;
    const float step = between / 60.0f;
    const float linear = std::min(1.0f, m_Blend + (m_Blend < 1.0f ? m_BlendRate * between : 0.0f));
    const float blend = linear * linear * (3.0f - 2.0f * linear);      // smoothstep: eases in and out
    m_WalkPose = (m_AnimClip == ClipRun ? 1.0f - blend : 0.0f) + (m_NextClip == ClipRun ? blend : 0.0f);
    m_IdlePose = (m_AnimClip == ClipIdle ? 1.0f - blend : 0.0f) + (m_NextClip == ClipIdle ? blend : 0.0f);
    // AnimationModel counts time in 1/60 s frames
    m_AnimationModel->SetLowerLayer(m_LegWeight > 0.0f ? g_Clips[m_LegClip].name : nullptr,
        (m_LegTime + step * m_LegSpeed) * 60.0f, Smooth(m_LegWeight));
    m_AnimationModel->SetHairWorld(GetMatrx());     // so the hair feels the player run and turn
    m_AnimationModel->Update(g_Clips[m_AnimClip].name, (m_AnimTime + step * m_AnimSpeed) * 60.0f,
        g_Clips[m_NextClip].name, (m_NextAnimTime + step * m_NextAnimSpeed) * 60.0f, blend);
    GameObject::Draw();

    // P5 outline: the model again, pushed out along its normals, front faces culled, flat dark
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    if (cs.outline && m_OutlineVS && m_FlatPS && m_CullFront && m_AnimationModel->UsesGpu())
    {
        ID3D11RasterizerState* saved = nullptr;
        ctx->RSGetState(&saved);
        ctx->RSSetState(Renderer::Raster(m_CullFront));
        ctx->PSSetShader(m_FlatPS, NULL, 0);
        m_AnimationModel->SetSkinShaderOverride(m_OutlineVS);
        m_AnimationModel->SetUntextured(true);  // flat colour: the whole model in one draw call
        m_AnimationModel->Draw();           // world matrix: still the player's (GameObject::Draw)
        m_AnimationModel->SetUntextured(false);
        m_AnimationModel->SetSkinShaderOverride(nullptr);
        ctx->RSSetState(saved);
        if (saved)
            saved->Release();
    }
    DrawWeapons(false);
}

// P5: b9 for characterPS / skinnedOutlineVS / flatColorPS. flat = the flat colour for this pass.
void Player::UploadCharacterBuffer(const float flat[4])
{
    if (!m_CharacterBuffer)
        return;
    const CharacterSettings& cs = GetCharacterSettings();
    const uint32_t rgb = CharacterTable()[(int)m_Class].color;
    const float r = ((rgb >> 16) & 0xff) / 255.0f, g = ((rgb >> 8) & 0xff) / 255.0f, b = (rgb & 0xff) / 255.0f;
    const float rim = cs.rim ? cs.rimStrength : 0.0f;
    const float data[20] =
    {
        r * rim, g * rim, b * rim, cs.rimPower,                 // RimColor
        cs.minLight, cs.minLight, cs.minLight * 1.05f, 0.0f,    // CharLight (a touch cool)
        flat[0], flat[1], flat[2], flat[3],                     // FlatColor
        cs.outlineWidth, 0.0f, 0.0f, 0.0f,                      // OutlineParams
        cs.toonBands, cs.toonSoftness, cs.toon ? 1.0f : 0.0f, 0.0f,     // ToonParams
    };
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->UpdateSubresource(m_CharacterBuffer, 0, nullptr, data, 0, 0);
    ctx->PSSetConstantBuffers(9, 1, &m_CharacterBuffer);
    ctx->VSSetConstantBuffers(9, 1, &m_CharacterBuffer);
}

// P5: where walls (or anything) hide the player, draw it as a see-through class-coloured shape.
// Runs after the whole world is drawn. Step 1 draws the player again with depth EQUAL and no
// colour: wherever the player is what you see, stencil becomes 1. Step 2 draws it with depth
// GREATER (behind something) where stencil != 1, so its own arms and body are never affected.
// Style (F1): dither = the real character through a checker of pixel holes, or a flat colour.
void Player::DrawSilhouette()
{
    const CharacterSettings& cs = GetCharacterSettings();
    if (!cs.silhouette || !m_BehindWalls || !m_FlatPS || !m_AnimationModel || !m_AnimationModel->UsesGpu() || IsDead())
        return;
    if (!m_StencilWrite || (Juice::GetSettings().hurtBlink && m_Invincible > 0.0f && m_DashTime <= 0.0f &&
        ((int)(m_Invincible * 14.0f) % 2) == 1))
        return;     // hidden on this blink frame

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    Renderer::SetAddBlendEnable(false);     // normal alpha blending
    ctx->PSSetShader(m_FlatPS, NULL, 0);
    Renderer::SetWorldMatrix(GetMatrx());

    const float invisible[4] = { 0.0f, 0.0f, 0.0f, 0.0f };     // alpha 0: marks stencil only
    UploadCharacterBuffer(invisible);
    ctx->OMSetDepthStencilState(m_StencilWrite, 1);
    m_AnimationModel->SetUntextured(true);  // stencil mark only: one draw call
    m_AnimationModel->Draw();               // the pose from this frame's Draw
    m_AnimationModel->SetUntextured(false);
    DrawWeapons(true);                      // depth only: the body behind the weapon is not "hidden"
    ctx->PSSetShader(m_FlatPS, NULL, 0);
    Renderer::SetWorldMatrix(GetMatrx());

    const uint32_t rgb = CharacterTable()[(int)m_Class].color;
    const float flat[4] = { ((rgb >> 16) & 0xff) / 255.0f, ((rgb >> 8) & 0xff) / 255.0f, (rgb & 0xff) / 255.0f, cs.silhouetteAlpha };
    UploadCharacterBuffer(flat);
    ctx->OMSetDepthStencilState(m_BehindWalls, 1);
    if (cs.silhouetteStyle == 0 && m_DitherPS)
    {
        // Dither: the real, lit character (and its weapon) through every other pixel
        ctx->PSSetShader(m_DitherPS, NULL, 0);
        m_AnimationModel->Draw();
        DrawWeapons(false, m_DitherPS);
    }
    else
    {
        // Flat: a see-through shape in the class colour
        ctx->PSSetShader(m_FlatPS, NULL, 0);
        m_AnimationModel->SetUntextured(true);
        m_AnimationModel->Draw();
        m_AnimationModel->SetUntextured(false);
    }
    Renderer::SetDepthEnable(true);
}

// P4: the held weapon on the hand bone (and a second one in the left hand for dual daggers).
// Mesh space -> grip at the origin, scaled to its length, turned to sit in the fist, moved to
// the palm -> hand bone -> the player. Uses the pose the model was just drawn with.
void Player::DrawWeapons(bool shadow, ID3D11PixelShader* ps)
{
    const CharacterSettings& cs = GetCharacterSettings();
    if (!cs.weapons)
        return;
    bool dual = false;
    const WeaponMesh mesh = WeaponMeshFor(m_Weapon, &dual);
    dual = dual && CharacterTable()[(int)m_Class].dualWield;
    ModelRenderer* model = m_WeaponModel[(int)mesh];
    if (mesh == WeaponMesh::None || !model)
        return;
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);              // the skinned model switched these
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    const bool mainPass = !shadow && !ps;
    if (!ps)
        ps = shadow ? nullptr : ((cs.weaponToon && m_CharacterPS) ? m_CharacterPS : m_PixelShader);   // toon bands like the body
    ctx->PSSetShader(ps, NULL, 0);
    for (int hand = 0; hand < (dual ? 2 : 1); hand++)
    {
        XMMATRIX m;
        if (!WeaponMatrix(hand, m))
            continue;
        Renderer::SetWorldMatrix(m);
        model->Draw();
    }

    // Toon outline on the weapon too: the mesh again, pushed out along its normals, front faces
    // culled, the body's flat dark colour and width (b9 is still set from Player::Draw)
    if (mainPass && cs.weaponOutline && cs.outline && m_WeaponOutlineVS && m_FlatPS && m_CullFront)
    {
        ID3D11RasterizerState* saved = nullptr;
        ctx->RSGetState(&saved);
        ctx->RSSetState(Renderer::Raster(m_CullFront));
        ctx->VSSetShader(m_WeaponOutlineVS, NULL, 0);
        ctx->PSSetShader(m_FlatPS, NULL, 0);
        for (int hand = 0; hand < (dual ? 2 : 1); hand++)
        {
            XMMATRIX m;
            if (!WeaponMatrix(hand, m))
                continue;
            Renderer::SetWorldMatrix(m);
            model->Draw();
        }
        ctx->RSSetState(saved);
        if (saved)
            saved->Release();
        ctx->VSSetShader(m_VertexShader, NULL, 0);
    }
}

// Mesh space -> world space for the weapon in one hand (0 right, 1 left). The chain, read
// left to right: move the grip point to the origin, scale to the table length, turn by the
// table rotation, move into the hand bone's grip spot, follow the bone (animated pose), then
// the player's own world matrix. DrawWeapons and GetBlade both use it, so the sword trail
// sits on the drawn blade (forTrail: except a class with idleRotInAttack, whose trail takes the
// attack-angle blade). False: no weapon mesh, no such hand or bone.
bool Player::WeaponMatrix(int hand, XMMATRIX& out, bool forTrail)
{
    bool dual = false;
    const WeaponMesh mesh = WeaponMeshFor(m_Weapon, &dual);
    dual = dual && CharacterTable()[(int)m_Class].dualWield;
    if (mesh == WeaponMesh::None || !m_AnimationModel || (hand == 1 && !dual))
        return false;
    const WeaponMeshDef& wm = WeaponMeshTable()[(int)mesh];
    const CharacterDef& ch = CharacterTable()[(int)m_Class];
    // Firing a bow: the bow shot holds the bow in the left hand and draws the string with the
    // right, so the bow moves to the left hand while it plays
    const bool left = hand == 1 || (mesh == WeaponMesh::Bow && m_ActionClip == ClipShoot);
    XMMATRIX socket;
    if (!m_AnimationModel->GetBoneMatrix(left ? ch.leftHand : ch.rightHand, socket))
        return false;
    const float* rot = left ? wm.left : wm.right;
    const float* grip = left ? ch.leftGrip : ch.rightGrip;
    // While walking, a clip that holds the fist differently (the Mage's pole walk) turns the weapon back
    XMMATRIX walk = XMMatrixIdentity();
    const float* wr = ch.walkWeaponRot;
    if (!left && m_WalkPose > 0.0f && (wr[0] != 0.0f || wr[1] != 0.0f || wr[2] != 0.0f))
    {
        const XMVECTOR q = XMQuaternionRotationRollPitchYaw(XMConvertToRadians(wr[0]), XMConvertToRadians(wr[1]), XMConvertToRadians(wr[2]));
        walk = XMMatrixRotationQuaternion(XMQuaternionSlerp(XMQuaternionIdentity(), q, std::min(1.0f, m_WalkPose)));
    }
    // The idle turn. A class that keeps it in attacks too (idleRotInAttack, the Rogue) still gives the
    // sword trail the attack-angle blade, so the trail sweeps along the swing, not a flat stub
    const XMMATRIX idleTurn = (forTrail && ch.idleRotInAttack) ? XMMatrixIdentity() : IdleWeaponTurn(ch, m_IdlePose);
    // Reverse grip: half a turn about the mesh's x axis at the grip, so the blade leaves the bottom of the fist
    const XMMATRIX flip = (ch.reverseGrip && mesh != WeaponMesh::Bow) ? XMMatrixRotationX(XM_PI) : XMMatrixIdentity();   // a bow is never held in reverse
    out = XMMatrixTranslation(-wm.grip[0], -wm.grip[1], -wm.grip[2]) * flip *
          XMMatrixScaling(wm.length, wm.length, wm.length) *
          XMMatrixRotationRollPitchYaw(XMConvertToRadians(rot[0]), XMConvertToRadians(rot[1]), XMConvertToRadians(rot[2])) *
          (!left ? idleTurn : XMMatrixIdentity()) *         // standing still: the idle clip's hold
          walk * XMMatrixTranslation(grip[0], grip[1], grip[2]) * socket * GetMatrx();
    // Walking with a staff like a pole: turn the weapon about its grip so the blade (the mesh's y
    // axis) points straight up in the world, by walkUpright x how much the walk shows
    const float upright = !left ? ch.walkUpright * std::min(1.0f, m_WalkPose) : 0.0f;
    if (upright > 0.0f)
    {
        const XMVECTOR gripPt = XMVector3TransformCoord(XMVectorSet(wm.grip[0], wm.grip[1], wm.grip[2], 1.0f), out);
        const XMVECTOR blade = XMVector3Normalize(XMVector3TransformNormal(XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f), out));
        const XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
        const XMVECTOR axis = XMVector3Cross(blade, up);
        const float len = XMVectorGetX(XMVector3Length(axis));
        if (len > 1e-4f)
        {
            const float angle = atan2f(len, XMVectorGetX(XMVector3Dot(blade, up))) * upright;
            const XMMATRIX turn = XMMatrixRotationAxis(XMVectorScale(axis, 1.0f / len), angle);
            const XMMATRIX toGrip = XMMatrixTranslationFromVector(XMVectorNegate(gripPt));
            out = out * toGrip * turn * XMMatrixTranslationFromVector(gripPt);
        }
    }
    return true;
}

// Sword VFX: the blade's base and tip in world space. inner / outer are heights along the
// blade in mesh units (the mesh's blade points up its y axis from the grip).
bool Player::GetBlade(int hand, XMFLOAT3& base, XMFLOAT3& tip, float inner, float outer)
{
    XMMATRIX m;
    if (!WeaponMatrix(hand, m, true))      // true: the attack-angle blade for the trail
        return false;
    const WeaponMeshDef& wm = WeaponMeshTable()[(int)WeaponMeshFor(m_Weapon, nullptr)];
    XMStoreFloat3(&base, XMVector3TransformCoord(XMVectorSet(wm.grip[0], inner, wm.grip[2], 1.0f), m));
    XMStoreFloat3(&tip, XMVector3TransformCoord(XMVectorSet(wm.grip[0], outer, wm.grip[2], 1.0f), m));
    return true;
}

// Shadow pass (M8): the character model, depth only. Uses last frame's animated pose.
void Player::DrawShadow()
{
    if (ShadowMap::IsLampPass())
        return;     // the lamp is inside the player: the player must not shadow its own lamp

    if (Juice::GetSettings().hurtBlink && m_Invincible > 0.0f && m_DashTime <= 0.0f && !IsDead() &&
        ((int)(m_Invincible * 14.0f) % 2) == 1)
        return;     // blinking: no shadow on the hidden frames either

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(nullptr, NULL, 0);
    Renderer::SetWorldMatrix(GetMatrx());
    m_AnimationModel->SetUntextured(true);  // depth only: one draw call, no textures
    m_AnimationModel->Draw();
    m_AnimationModel->SetUntextured(false);
    DrawWeapons(true);      // P4: the weapon casts a shadow too
}

void Player::SetAnimation(int clip, float speed, bool restart)
{
    if (clip == m_NextClip && !restart)
    {
        m_NextAnimSpeed = speed;
        return;
    }
    // The clip playing now fades out from where it is; the new one starts at its start time
    m_AnimClip = m_NextClip;
    m_AnimTime = m_NextAnimTime;
    m_AnimSpeed = m_NextAnimSpeed;

    const ClipFile& c = g_Clips[clip];
    m_NextClip = clip;
    // P4: a looping clip the leg layer is already playing continues in step (no foot pop)
    m_NextAnimTime = c.loop ? ((clip == m_LegClip && m_LegWeight > 0.01f) ? m_LegTime : 0.0f) : c.start;
    m_NextAnimSpeed = speed;
    m_Blend = 0.0f;
    m_BlendRate = (1.0f / 60.0f) / std::max(c.blendIn, 1.0f / 60.0f);
}

// Start a one-shot clip that lasts duration seconds. snappy (attacks, throws): the wind-up is
// squeezed into kStartupMin..kStartupMax so the hit lands quickly, and the follow-through
// fills the rest. Otherwise the clip just plays at one speed.
void Player::PlayAction(Action action, int clip, float duration, bool snappy)
{
    if (m_HitPending)
        OnActionHit();                  // a swing cut short still lands: never lose its damage

    const ClipFile& c = g_Clips[clip];
    duration = std::max(duration, 0.05f);
    const float windUp = c.hit - c.start, followThrough = c.end - c.hit;
    if (snappy)
    {
        const float startup = std::max(kStartupMin, std::min(kStartupMax * c.time, duration * kStartupShare));   // a slow move (time > 1) may wind up longer
        m_ActionSpeed1 = std::max(1.0f, std::min(4.5f, windUp / startup));
        const float recovery = std::max(0.05f, duration - windUp / m_ActionSpeed1);
        m_ActionSpeed2 = std::max(0.6f, std::min(3.0f, followThrough / recovery));
    }
    else
        m_ActionSpeed1 = m_ActionSpeed2 = std::max(0.25f, std::min(4.0f, (c.end - c.start) / duration));

    m_Action = action;
    m_ActionClip = clip;
    m_HitPending = action == Action::Attack || action == Action::Mine || action == Action::Bolt;
    SetAnimation(clip, m_ActionSpeed1, true);
}

// Each update, after the animation moved on: land the hit when the clip reaches it, switch to
// the follow-through speed, and end the action at the clip's end.
void Player::UpdateAction()
{
    if (m_Action == Action::None)
        return;
    if (m_ActionClip < 0 || m_NextClip != m_ActionClip)
    {
        // something else took over the animation: finish the action now
        if (m_HitPending)
            OnActionHit();
        m_Action = Action::None;
        m_ActionClip = -1;
        return;
    }
    const ClipFile& c = g_Clips[m_ActionClip];
    if (m_HitPending && m_NextAnimTime >= c.hit)
        OnActionHit();
    m_NextAnimSpeed = m_NextAnimTime < c.hit ? m_ActionSpeed1 : m_ActionSpeed2;
    if (m_NextAnimTime >= c.end)
    {
        m_Action = Action::None;        // UpdateGround fades back to idle / run next update
        m_ActionClip = -1;
    }
}

void Player::PlaySkillMove(int clip, float duration)
{
    if (IsDead() || clip < 0 || clip >= ClipCount)
        return;
    m_SnapTurn = true;                  // faces the aim at once, like a swing
    PlayAction(Action::Skill, clip, duration, true);
}

// The button was pressed (or held) and the cooldown is over: aim now, then pick the swing.
//   bolt weapons    a bow: the bow shot (ClipShoot), the arrow leaves at the string's release.
//                   Others: the throw clip; the bolt leaves the hand at its release. A class with
//                   no throw clip (the Mage) casts on its combo swings instead
//   blocks only     the overhead mining swing (no monster within reach), or the normal combo
//                   swing for a class with no mining clip (the Mage)
//   otherwise       the next combo swing: Attack1 -> 2 -> 3 (the Mage: 1 -> 2), the last hitting harder
void Player::StartAttack()
{
    // A swing cut short by this one (spamming) lands now, with its own shape, direction and damage,
    // before any of them are changed for the new swing below. (PlayAction would land it too, but
    // only after m_Thrust, m_SlashDir and m_ActionDamageScale already belong to the next swing.)
    if (m_HitPending)
        OnActionHit();
    const WeaponDef& w = GetWeaponDef();
    const float duration = m_AttackRate / m_AttackSpeed;        // the swing fills the cooldown
    m_ActionDamageScale = 1.0f;
    m_SnapTurn = true;          // P4: the swing faces the aim at once (no smooth turn)

    const CharacterDef& ch = CharacterTable()[(int)m_Class];
    const int swings = std::max(1, std::min(3, ch.comboSwings));
    // The next combo swing: picks the clip, makes the cooldown wait for a slow move, and plays it
    // as the given action (a melee swing, a bolt cast or a mining swing)
    auto comboSwing = [&](Action action)
    {
        if (m_ComboTimer <= 0.0f)
            m_Combo = 0;                    // too long since the last swing: start over
        m_Combo %= swings;
        const int clip = ClipAttack1 + m_Combo;
        // A slower move (the thrust, the Mage's casts) plays longer, and the next swing waits for it
        const float swing = duration * g_Clips[clip].time;
        m_AttackCooldown = std::max(m_AttackCooldown, swing);
        if (action != Action::Mine && swings > 1 && m_Combo == swings - 1)
            m_ActionDamageScale = kComboFinisherDamage;
        m_SlashDir = (clip == ClipAttack2) ? -1.0f : 1.0f;     // the middle swing goes the other way
        m_Thrust = action == Action::Attack && g_Clips[clip].thrust;   // the Warrior's second attack is a stab
        m_Combo = (m_Combo + 1) % swings;
        m_ComboTimer = swing + kComboWindow;
        PlayAction(action, clip, swing, true);
    };

    if (w.bolt)
    {
        m_AttackAngle = AimAngle(7.0f);
        if (w.fam == WFam::Shot)
            PlayAction(Action::Bolt, ClipShoot, duration, true);   // a bow: the bow shot, the arrow leaves at the release
        else if (ch.throwClip)
            PlayAction(Action::Bolt, ClipThrow, duration, true);
        else
            comboSwing(Action::Bolt);       // the Mage swings her staff and the bolt leaves at the hit
        return;
    }

    m_AttackAngle = AimAngle(Reach() + 1.3f);   // also turns the model to face the swing
    VFX::ReachSwing();                          // "while attacking": the reach ring shows

    bool mining = false;
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    float targetAngle = m_AttackAngle;
    if (!monsters || !monsters->FindTarget(m_Position.x, m_Position.z, Reach() + 0.3f, targetAngle))
    {
        TileMap* map = Manager::GetGameObj<TileMap>();
        int hits[16];
        mining = map && map->BlocksInArc(m_Position.x, m_Position.z, m_AttackAngle, Reach(), Arc(), hits, 16) > 0;
    }
    if (mining)
    {
        m_Thrust = false;
        if (ch.mineClip)
        {
            m_Combo = 0;
            PlayAction(Action::Mine, ClipMine, duration, true);
        }
        else
            comboSwing(Action::Mine);       // no mining clip: the normal swing breaks the blocks
        Sfx::Play(SfxId::SwingHeavy, 0.6f);
        return;
    }

    comboSwing(Action::Attack);
    // The whoosh starts with the wind-up, so its loudest part meets the hit
    Sfx::Play(duration >= kHeavySwing ? SfxId::SwingHeavy : SfxId::Swing, 0.7f, 0.1f);
}

// The swing lands (or the bolt leaves the hand), plus a Twin Strike roll for a second hit 0.1 s later.
void Player::OnActionHit()
{
    m_HitPending = false;
    if (IsDead())
        return;
    const WeaponDef& w = GetWeaponDef();
    const bool finisher = m_ActionDamageScale > 1.0f;
    const int killsBefore = m_Kills;
    m_SwingCrit = false;
    const int hits = DoAttack(m_AttackAngle, m_ActionDamageScale);

    if (w.bolt)
        Sfx::Play(SfxId::Cast, 0.8f);
    else if (m_Action == Action::Attack)
    {
        // The slash arc shows exactly where the swing reached (whiffs get it too)
        const uint32_t rgb = w.elem == Elem::None ? 0xfff3d6 : kElem[(int)w.elem].color;
        // VFX (sword): the crescent flash on the swing plane; it can replace the old slash band
        const bool spear = m_Weapon == WeaponId::BarbedSpear && VFX::GetSettings().spearFx;
        // the pickaxe chops overhead: its own arc down onto the point instead of a sideways crescent
        const bool pickChop = m_Weapon == WeaponId::MinerPickaxe && !m_Thrust && VFX::GetSettings().pickaxeFx;
        if (pickChop)
            VFX::PickChop(m_Position.x, m_Position.z, m_AttackAngle, HitReach(), finisher);
        else if (m_Thrust || spear)     // a stab: an arrow-like streak forward, no sweeping band (a spear always stabs)
            VFX::Thrust(m_Position.x, m_Position.z, m_AttackAngle, HitReach(), finisher, w.elem, spear);
        else
            VFX::Swing(m_Position.x, m_Position.z, m_AttackAngle, HitReach(), HitArc(), m_SlashDir, finisher, w.elem,
                       w.fam == WFam::Knife || m_Weapon == WeaponId::RogueDaggers,     // daggers: quick X cuts
                       w.fam == WFam::Heavy || m_Weapon == WeaponId::RockbreakerMaul,  // axes, hammers: a heavy blow
                       m_Weapon == WeaponId::ThunderHammer || m_Weapon == WeaponId::RockbreakerMaul);   // hammers smash
        if (m_Weapon == WeaponId::MinerPickaxe)
        {
            // the pick point bites the floor in front (whiffs too: it hits the ground either way)
            const float r = HitReach() * 0.8f;
            VFX::PickStrike(m_Position.x + cosf(m_AttackAngle) * r, m_Position.z + sinf(m_AttackAngle) * r, m_AttackAngle, finisher);
        }
        if (!m_Thrust && !spear && !pickChop && !VFX::ReplacesSlash())
            Juice::Slash(m_Position.x, m_Position.z, m_AttackAngle, HitReach(), HitArc(), rgb, m_SlashDir, finisher);
    }
    // Weight only when something was hit: a whiff gets the whoosh and the arc, nothing else.
    // That contrast is what makes hits feel heavy.
    if (hits > 0)
    {
        float stop = kHitStopNormal;
        if (m_SwingCrit || m_Kills > killsBefore)
            stop = kHitStopBig;
        if (finisher)
            stop = kHitStopFinisher;
        Juice::HitStop(stop);
        Juice::Kick(cosf(m_AttackAngle), sinf(m_AttackAngle), finisher ? kKickFinisher : kKickNormal);
        Juice::Shake(finisher ? 0.08f : 0.03f);
        if (m_Weapon == WeaponId::MinerPickaxe && m_Action == Action::Attack)
        {
            // a clink where the point meets the monster
            const float r = HitReach() * 0.65f;
            VFX::PickClink(m_Position.x + cosf(m_AttackAngle) * r, 0.55f, m_Position.z + sinf(m_AttackAngle) * r,
                           m_AttackAngle, finisher);
        }
    }
    static std::mt19937 rng(std::random_device{}());
    if (m_Twin > 0.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) < m_Twin)
        m_TwinTimer = 0.1f;
}

float Player::RollDamage(float base)
{
    static std::mt19937 rng(std::random_device{}());
    m_LastCrit = std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) < GetCrit();     // C5: includes the weapon crit
    if (m_LastCrit)
    {
        DebugUI::Log("Critical!");
        return base * 2.0f;
    }
    return base;
}

// Keyboard auto-aim: the nearest monster the player can see within reach, else facing.
float Player::AimAngle(float reach)
{
    // Mouse aim: straight at the cursor on the floor
    float mouseX, mouseZ;
    if (MouseAim::Active() && MouseAim::GetPoint(mouseX, mouseZ))
    {
        const float dx = mouseX - m_Position.x, dz = mouseZ - m_Position.z;
        if (dx * dx + dz * dz > 0.0025f)
        {
            const float a = atan2f(dz, dx);
            m_Facing = Vector3(cosf(a), 0.0f, sinf(a));
            return a;
        }
    }

    float angle = atan2f(m_Facing.z, m_Facing.x);
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    if (monsters && monsters->FindTarget(m_Position.x, m_Position.z, reach, angle))
        m_Facing = Vector3(cosf(angle), 0.0f, sinf(angle));     // turn to face the target
    return angle;
}

namespace
{
    const float kDynamiteRadius = 1.9f;         // x the Big Bomb blast multiplier
    const uint32_t kBombAimColor = 0xffb050;
    const uint32_t kDynamiteAimColor = 0xff6040;

    bool SkillKeyHeld() { return Input::GetKeyPress('K') || Input::GetKeyPress(VK_SHIFT) || Input::GetKeyPress(VK_RBUTTON); }
    bool SkillKeyTrigger() { return Input::GetKeyTrigger('K') || Input::GetKeyTrigger(VK_SHIFT) || Input::GetKeyTrigger(VK_RBUTTON); }
}

float Player::AimPoint(float reach, float autoDistance, float& distance, bool useMouse)
{
    const float px = m_Position.x, pz = m_Position.z;
    float mx, mz;
    if (useMouse && MouseAim::Active() && MouseAim::GetPoint(mx, mz))
    {
        const float dx = mx - px, dz = mz - pz;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d > 0.05f)
        {
            const float a = atan2f(dz, dx);
            m_Facing = Vector3(cosf(a), 0.0f, sinf(a));
            distance = std::min(d, reach);
            return a;
        }
        distance = 0.0f;                // the cursor is on the player: at your feet
        return atan2f(m_Facing.z, m_Facing.x);
    }
    // Keyboard: toward the nearest visible monster (else facing), a set distance
    float angle = atan2f(m_Facing.z, m_Facing.x);
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    if (monsters && monsters->FindTarget(px, pz, reach + 0.5f, angle))
        m_Facing = Vector3(cosf(angle), 0.0f, sinf(angle));
    distance = std::min(reach, autoDistance);
    return angle;
}

void Player::ThrowTarget(float reach, float autoDistance, float& tx, float& tz, bool useMouse)
{
    float d;
    const float a = AimPoint(reach, autoDistance, d, useMouse);
    tx = m_Position.x + cosf(a) * d;
    tz = m_Position.z + sinf(a) * d;
    if (const TileMap* map = Manager::GetGameObj<TileMap>())
        map->StopAtWall(m_Position.x, m_Position.z, tx, tz);
}

// Hold E (or the Miner's skill key) to aim, release to throw. With holdToAim off, a press
// throws at once (still at the cursor while the mouse is in use).
void Player::UpdateThrowAim()
{
    const bool hold = MouseAim::GetSettings().holdToAim;

    // Bombs
    if (Input::GetKeyTrigger('E'))
    {
        if (!hold)
            ThrowBombItem();
        else if (m_Aiming == Aim::None && m_Bag.Count(MatId::Bomb) > 0)
            m_Aiming = Aim::Bomb;
    }
    if (m_Aiming == Aim::Bomb && !Input::GetKeyPress('E'))
    {
        m_Aiming = Aim::None;
        ThrowBombItem();
    }

    // Dynamite (of the class skills only the Miner's is a throw)
    if (m_Class != PlayerClass::Miner || !hold)
        return;
    if ((SkillKeyTrigger() || m_SkillBuffer > 0.0f) && m_Aiming == Aim::None && m_SkillTimer <= 0.0f && m_DashTime <= 0.0f)
    {
        m_SkillBuffer = 0.0f;
        if (SkillKeyHeld())
            m_Aiming = Aim::Dynamite;
        else
            UseSkill();                 // tapped during hit-stop and already let go: throw now
    }
    if (m_Aiming == Aim::Dynamite && !SkillKeyHeld())
    {
        m_Aiming = Aim::None;
        if (m_SkillTimer <= 0.0f && m_DashTime <= 0.0f)
            UseSkill();
    }
}

void Player::DrawAimPreview()
{
    if (m_Aiming == Aim::None)
        return;
    if (MenuOpen() || IsDead() || !MouseAim::GetSettings().holdToAim)
    {
        m_Aiming = Aim::None;           // a menu, death or the option turned off: no throw
        return;
    }
    const bool bomb = m_Aiming == Aim::Bomb;
    float tx, tz;
    ThrowTarget(kBombThrowRange, kBombAutoDistance, tx, tz);
    MouseAim::DrawThrowPreview(m_Position.x, m_Position.z, kBombThrowRange, tx, tz,
        (bomb ? kBombRadius : kDynamiteRadius) * m_Blast, bomb ? kBombAimColor : kDynamiteAimColor);
}

float Player::Arc() const
{
    // Broad Blade widens the swing a little too, up to 1.4 pi
    return std::min(XM_PI * 1.4f, m_AttackArc * (1.0f + (m_Area - 1.0f) * 0.6f));
}

float Player::HitReach() const
{
    return m_Thrust && m_Action == Action::Attack ? Reach() * kThrustReach : Reach();
}

float Player::HitArc() const
{
    return m_Thrust && m_Action == Action::Attack ? kThrustArc : Arc();
}

// C5: bolt weapons fire a bolt (three with Split Bolt); melee weapons swing at monsters and
// blocks in the arc (plus a slash wave with Sword Wave or the Crystal Blade, and the Thunder
// Hammer's shockwave 1.1 tiles ahead).
int Player::DoAttack(float angle, float damageScale)
{
    const WeaponDef& w = GetWeaponDef();
    const uint32_t rgb = w.elem == Elem::None ? 0xb090ff : kElem[(int)w.elem].color;   // no element: violet
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();

    if (w.bolt)
    {
        if (projectiles)
        {
            const int shots = m_SplitBolt ? 3 : 1;          // Split Bolt fans any bolt weapon into 3
            const float spread[3] = { 0.0f, -0.28f, 0.28f };
            for (int k = 0; k < shots; k++)
                projectiles->FireBolt(m_Position.x, m_Position.z, angle + spread[k], RollDamage(AttackNow() * damageScale),
                    GetMinePower(), w.boltSpeed, w.pierce, w.burst, rgb, 0.0f, w.fam == WFam::Shot);
        }
        if (w.fam == WFam::Shot)
            VFX::BowRelease(m_Position.x, m_Position.z, angle, w.elem);   // the string snaps: speed lines and a puff
        else if (m_Class == PlayerClass::Mage)
            VFX::CastCircle(m_Position.x, m_Position.z, angle, rgb);     // a rune circle in front, facing the shot
        return 0;                       // bolts hit later (Projectiles)
    }

    const float facing = angle;         // aimed when the swing started (StartAttack)

    Monsters* monsters = Manager::GetGameObj<Monsters>();
    const float damage = RollDamage(AttackNow() * damageScale);
    m_SwingCrit = m_LastCrit;           // the rolls below (wave, shockwave) must not change it
    const int hits = monsters ? monsters->HitInArc(m_Position.x, m_Position.z, facing, HitReach(), HitArc(), damage) : 0;

    if ((m_SwordWave || w.wave) && projectiles)
        projectiles->FireWave(m_Position.x, m_Position.z, facing,
            RollDamage(ceilf(AttackNow() * 0.7f)), GetMinePower() * 0.5f);

    if (w.shock > 0.0f && projectiles)      // Thunder Hammer: shockwave 1.1 tiles ahead, 50% damage
    {
        projectiles->SoftBlast(m_Position.x + cosf(facing) * 1.1f, m_Position.z + sinf(facing) * 1.1f,
            w.shock, RollDamage(ceilf(AttackNow() * 0.5f)), rgb);
        VFX::ZapStrike(m_Position.x + cosf(facing) * 1.1f, m_Position.z + sinf(facing) * 1.1f, 1.0f);   // lightning lands there
    }

    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return hits;
    int blocks[16];
    const int count = map->BlocksInArc(m_Position.x, m_Position.z, facing, HitReach(), HitArc(), blocks, 16);
    for (int k = 0; k < count; k++)
        MineTile(blocks[k] % TileMap::W, blocks[k] / TileMap::W, GetMinePower(), m_Weapon == WeaponId::MinerPickaxe);
    return hits;
}

// K / Shift: the class skill, then its cooldown.
void Player::UseSkill()
{
    if (IsDead())
        return;
    if (m_HitPending)
        OnActionHit();                      // a swing still winding up lands first, then the skill

    m_SkillTimer = GetSkillCooldown();      // Focus shortens it

    Monsters* monsters = Manager::GetGameObj<Monsters>();
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    Camera* camera = Manager::GetGameObj<Camera>();
    const float x = m_Position.x, z = m_Position.z;

    switch (m_Class)
    {
    case PlayerClass::Warrior:      // Whirlwind: full circle, radius 1.9, 2x attack and mining
    {
        if (monsters)
            monsters->HitInArc(x, z, 0.0f, 1.9f * m_Area, XM_2PI, RollDamage(AttackNow() * 2.0f));
        if (map)
        {
            int hits[32];
            const int count = map->BlocksInArc(x, z, 0.0f, 1.9f * m_Area, XM_2PI, hits, 32);
            for (int k = 0; k < count; k++)
                MineTile(hits[k] % TileMap::W, hits[k] / TileMap::W, GetMinePower() * 2.0f);
        }
        if (projectiles)
            projectiles->AddRing(x, z, 1.9f * m_Area, 0xfff3b0, 0.3f);
        if (camera)
            Juice::Shake(0.15f);
        PlaySkillMove(ClipSkill, 0.6f);     // the great sword spin (the hit above is already done)
        DebugUI::Log("Whirlwind!");
        break;
    }
    case PlayerClass::Miner:        // Dynamite: thrown at the aim (up to 4.5 tiles), radius 1.9, 3x attack and mining
    {
        float tx, tz;
        ThrowTarget(kBombThrowRange, kBombAutoDistance, tx, tz);
        if (projectiles)
            projectiles->ThrowBomb(x, z, tx, tz,
                kDynamiteRadius * m_Blast, RollDamage(AttackNow() * 3.0f), GetMinePower() * 3.0f);   // Big Bomb: x1.4 radius
        PlaySkillMove(ClipThrow, 0.45f);    // the throw, as for a crafted bomb
        DebugUI::Log("Dynamite!");
        break;
    }
    case PlayerClass::Mage:         // Frost Nova: radius 3.5, 1x attack, freeze 2.5 s, mines blocks within 3
    {
        if (monsters)
            monsters->HitInRadius(x, z, 3.5f, RollDamage(AttackNow()), 5.0f, 2.5f);
        for (int tz = (int)floorf(z - 3.0f); tz <= (int)floorf(z + 3.0f); tz++)
            for (int tx = (int)floorf(x - 3.0f); tx <= (int)floorf(x + 3.0f); tx++)
            {
                const float dx = tx + 0.5f - x, dz = tz + 0.5f - z;
                if (dx * dx + dz * dz <= 9.0f)
                    MineTile(tx, tz, GetMinePower());
            }
        if (projectiles)
            projectiles->AddRing(x, z, 3.5f, 0x6fdcea, 0.45f);
        VFX::IceNova(x, z, 3.5f);       // ice spikes out of the floor, frost mist, flying shards
        Lighting::Flash(x, 1.2f, z, 6.0f, 0x6fdcea, 4.0f);
        PlaySkillMove(ClipAttack1, 0.5f);   // a sweep of the staff as the cast
        DebugUI::Log("Frost Nova!");
        break;
    }
    default:                        // Rogue - Shadow Dash: 24 tiles/s for 0.17 s, invincible
    {
        StartDash(AimAngle(4.0f), 0.17f, 24.0f, RollDamage(AttackNow() * 1.5f), 0.0f, 0.4f);   // one crit roll
        DebugUI::Log("Shadow Dash!");
        break;
    }
    }
}

// Mine one tile (does nothing if it is not a block). Used by swings, bolts, bombs and skills.
// C2: a pickaxe below the ore's tier does nothing; a broken block drops its metal and stone.
void Player::MineTile(int x, int z, float power, bool pickSwing)
{
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    const MineResult result = map->MineBlock(x, z, power, m_PickTier);
    if (!result.hit)
        return;

    if (result.townRock)
    {
        // a rock in the town field: grey chips, and it crumbles away; it drops nothing
        const uint32_t rockRgb = 0x9a948c;
        if (pickSwing)
        {
            const float cx = x + 0.5f, cz = z + 0.5f;
            const float back = atan2f(m_Position.z - cz, m_Position.x - cx);
            VFX::OreSparks(cx + cosf(back) * 0.5f, cz + sinf(back) * 0.5f, back, rockRgb, result.broken, false);
        }
        if (result.broken)
            Juice::BlockBreak(x, z, rockRgb, 0);
        else
            Juice::BlockHit(x, z, rockRgb);
        return;
    }

    const uint32_t oreRgb = OreRgb(result.grade);
    if (pickSwing)
    {
        // a pickaxe swing: sparks and chips of the ore fly out of the face toward the swinger
        const float cx = x + 0.5f, cz = z + 0.5f;
        const float back = atan2f(m_Position.z - cz, m_Position.x - cx);
        VFX::OreSparks(cx + cosf(back) * 0.5f, cz + sinf(back) * 0.5f, back, oreRgb, result.broken, result.locked);
    }
    if (result.locked)
    {
        Juice::NeedPick(x, z, kPickTier[result.grade].name);     // e.g. silver ore needs the Copper Pick
        return;
    }
    if (!result.broken)
    {
        Juice::BlockHit(x, z, oreRgb);
        return;
    }

    Juice::BlockBreak(x, z, oreRgb, result.grade);
    if (GetWeaponDef().elem == Elem::Earth)
        QueueVein(x, z, result.grade);  // C6: the rest of the vein follows
    DebugUI::Log("You dug out %s. (%d blocks left)", Tr(kOre[result.grade].name), map->GetBlocksLeft());
    m_BlocksBroken++;

    const float bx = x + 0.5f, bz = z + 0.5f;

    // Drops: the ore's metal (+1 for the Miner) and 1-2 stone, popping out as pickups
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
    {
        static std::mt19937 rng(std::random_device{}());
        const OreDef& ore = kOre[result.grade];
        const int metal = std::uniform_int_distribution<int>(ore.dropMin, ore.dropMax)(rng) + m_ExtraOre;
        const int stone = std::uniform_int_distribution<int>(kStoneDropMin, kStoneDropMax)(rng);
        pickups->Spawn(kOreMaterial[result.grade], metal, bx, bz);
        pickups->Spawn(MatId::Stone, stone, bx, bz);
    }

    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    if (m_Aftershock > 0.0f)            // Aftershock: hurt monsters around the broken block
    {
        Monsters* monsters = Manager::GetGameObj<Monsters>();
        if (monsters)
            monsters->HitInRadius(bx, bz, 2.0f, m_Aftershock, 4.0f, 0.0f, false);
        if (projectiles)
            projectiles->AddRing(bx, bz, 2.2f, 0xffb35a);
    }
    if (m_ChainBlast && projectiles)    // Chain Blast: the block explodes 0.18 s later
        projectiles->QueueExplosion(bx, bz, 0.18f, 1.7f, AttackNow() * 2.0f, GetMinePower() * 1.5f);
}

// C2: mining power = the class's mining + the pickaxe tier's bonus (0 / 2 / 4 / 7 / 11)
// C5: times the held weapon's mining multiplier (Thunder Hammer x2.0 ... Venom Bow x0.4)
float Player::GetMinePower() const
{
    const float base = m_MinePower + kPickTier[std::min(std::max(m_PickTier, 0), kPickTierCount - 1)].value;
    const WeaponDef& w = kWeapon[(int)m_Weapon];
    const float earth = w.elem == Elem::Earth ? Elements::GetSettings().miningMultiplier : 1.0f;   // C6
    return base * w.mine * earth;
}

// ---------------------------------------------------------------- C7: dash and blink

void Player::StartDash(float angle, float time, float speed, float damage, float freezeSeconds, float invincible)
{
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    m_DashAngle = angle;
    m_DashTime = time;
    m_DashSpeed = speed;
    m_DashDamage = damage;
    m_DashFreeze = freezeSeconds;
    m_DashId = monsters ? monsters->NewHitId() : m_DashId + 1;   // ids shared with waves and bolts
    m_Invincible = std::max(m_Invincible, invincible);
}

void Player::BlinkTarget(float angle, float distance, float& x, float& z) const
{
    x = m_Position.x;
    z = m_Position.z;
    const TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    // Walk forward in small steps; stop at the first step that would touch a wall or block
    const float dx = cosf(angle), dz = sinf(angle);
    for (float d = 0.1f; d <= distance + 0.001f; d += 0.1f)
    {
        const float nx = m_Position.x + dx * d, nz = m_Position.z + dz * d;
        // the player's 0.3 half-width box against walls and blocks (same test as TileMap's sliding)
        const float half = 0.3f, eps = 0.001f;
        bool hit = false;
        for (int tz = (int)floorf(nz - half); tz <= (int)floorf(nz + half - eps) && !hit; tz++)
            for (int tx = (int)floorf(nx - half); tx <= (int)floorf(nx + half - eps) && !hit; tx++)
                hit = map->Blocks(tx, tz);
        if (hit)
            break;
        x = nx;
        z = nz;
    }
}

void Player::Blink(float angle, float distance, float invincible)
{
    if (!Manager::GetGameObj<TileMap>())
        return;
    float x, z;
    BlinkTarget(angle, distance, x, z);
    Juice::Debris(m_Position.x, 0.5f, m_Position.z, 0xb090ff, 10, 0.8f);
    m_Position.x = x;
    m_Position.z = z;
    m_Velocity.x = m_Velocity.z = 0.0f;
    SnapInterpolation();                // a teleport: no smooth drawing from the old spot
    m_Invincible = std::max(m_Invincible, invincible);
    Juice::Debris(x, 0.5f, z, 0xb090ff, 10, 0.8f);
}

// ---------------------------------------------------------------- C6: Earth veins

// Queue the 4 neighbours of a broken block that hold ore of the same tier
void Player::QueueVein(int x, int z, int grade)
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    const int dx[4] = { 1, -1, 0, 0 }, dz[4] = { 0, 0, 1, -1 };
    for (int k = 0; k < 4; k++)
    {
        const int nx = x + dx[k], nz = z + dz[k];
        if (map->GetOreGrade(nx, nz) != grade)
            continue;
        bool queued = false;
        for (const VeinBreak& v : m_Vein)
            queued = queued || (v.x == nx && v.z == nz);
        if (!queued)
            m_Vein.push_back({ nx, nz, grade, Elements::GetSettings().veinDelay });
        m_VeinSeed = map->GetSeed();
    }
}

// Break queued vein blocks when their timer runs out; each break queues its own neighbours
// (MineTile does that while an Earth weapon is held), so the whole vein falls.
void Player::UpdateVein(float dt)
{
    const TileMap* current = Manager::GetGameObj<TileMap>();
    if (!current || current->GetSeed() != m_VeinSeed)
        m_Vein.clear();                 // left the floor: the rest of the vein stays
    for (size_t i = 0; i < m_Vein.size();)
    {
        m_Vein[i].timer -= dt;
        if (m_Vein[i].timer > 0.0f)
        {
            i++;
            continue;
        }
        const VeinBreak v = m_Vein[i];
        m_Vein[i] = m_Vein.back();      // swap-and-pop before MineTile adds more
        m_Vein.pop_back();
        const TileMap* map = Manager::GetGameObj<TileMap>();
        if (map && map->GetOreGrade(v.x, v.z) == v.grade)
            MineTile(v.x, v.z, 1.0e6f); // breaks it outright if the pick allows the tier
    }
}

// ---------------------------------------------------------------- C5: weapons

bool Player::CanUseWeapon(WeaponId id) const
{
    return Crafting::GetSettings().ignoreClassLock || ClassCanUse((int)m_Class, id);
}

bool Player::EquipWeapon(WeaponId id)
{
    if (!OwnsWeapon(id) || !CanUseWeapon(id))
        return false;
    const WeaponDef& w = kWeapon[(int)id];
    m_Weapon = id;
    m_AttackRate = w.cooldown;
    m_AttackRange = w.range;
    m_AttackArc = w.arc;
    m_AttackCooldown = w.cooldown / m_AttackSpeed;     // equipping restarts the attack timer
    m_TwinTimer = 0.0f;                                 // no Twin Strike from the old weapon
    m_State = STATE_GROUND;
    DebugUI::Log("Equipped %s.", Tr(w.name));
    return true;
}


void Player::SetPickTier(int tier)
{
    m_PickTier = std::min(std::max(tier, 0), kPickTierCount - 1);
}

// ---------------------------------------------------------------- C3: gear, upgrades, items

int Player::GetArmor() const
{
    return m_Armor + (int)kArmorTier[m_ArmorTier].value;      // Iron Skin cards + crafted armor
}

void Player::SetArmorTier(int tier)
{
    tier = std::min(std::max(tier, 0), kArmorTierCount - 1);
    const int hpChange = kArmorTier[tier].maxHp - kArmorTier[m_ArmorTier].maxHp;
    m_ArmorTier = tier;
    m_MaxHp = std::max(1, m_MaxHp + hpChange);
    m_Hp = std::min(m_MaxHp, std::max(1, m_Hp + hpChange));
}

void Player::SetLampTier(int tier)
{
    m_LampTier = std::min(std::max(tier, 0), kLampTierCount - 1);
    m_LampBonus = kLampTier[m_LampTier].value;              // +0 / 1 / 2 / 3 tiles of lamp radius
}

void Player::ApplyUpgrade(UpgradeId id)
{
    const int i = (int)id;
    if (m_Upgrades[i] >= kUpgrade[i].max)
        return;
    m_Upgrades[i]++;
    switch (id)
    {
    case UpgradeId::BiggerBag:  m_Bag.SetSlotCount(m_Bag.SlotCount() + 4); break;
    case UpgradeId::HeartCharm: m_MaxHp += 8; m_Hp = std::min(m_MaxHp, m_Hp + 8); break;
    case UpgradeId::SwiftBoots: m_Speed *= 1.1f; break;
    default: break;
    }
}

// E: a crafted bomb, thrown at the aim (up to 4.5 tiles; 3.4 with keyboard auto-aim). Shares Dynamite's projectile:
// radius 1.5 x Big Bomb, damage 2x attack, mining 2x.
void Player::ThrowBombItem()
{
    if (IsDead() || m_Bag.Count(MatId::Bomb) <= 0)
        return;
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    if (!projectiles)
        return;
    m_Bag.Take(MatId::Bomb, 1);
    float tx, tz;
    ThrowTarget(kBombThrowRange, kBombAutoDistance, tx, tz);
    if (!IsBusyAttacking() && CharacterTable()[(int)m_Class].throwClip)   // the throw clip, from just before its release
        PlayAction(Action::Throw, ClipThrow, 0.45f, true);
    const float x = m_Position.x, z = m_Position.z;
    projectiles->ThrowBomb(x, z, tx, tz,
        kBombRadius * m_Blast, RollDamage(AttackNow() * kBombDamageScale), GetMinePower() * kBombMiningScale);
    DebugUI::Log("You throw a bomb. (%d left)", m_Bag.Count(MatId::Bomb));
}

// F: a crafted torch at your feet. It lights the floor until you leave it (max 6, not in the town).
void Player::PlaceTorch()
{
    if (IsDead() || m_Bag.Count(MatId::Torch) <= 0)
        return;
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    if (map->IsTown())
    {
        Juice::Number(m_Position.x, 1.6f, m_Position.z, Tr("It's bright out here."), 0xffd090);
        return;
    }
    if (map->TorchCount() >= kTorchMaxPerFloor)
    {
        Juice::Number(m_Position.x, 1.6f, m_Position.z, Tr("No more torches on this floor."), 0xff8a7a);
        return;
    }
    if (!map->AddTorch(m_Position.x, m_Position.z))
        return;
    m_Bag.Take(MatId::Torch, 1);
    DebugUI::Log("You place a torch. (%d/%d on this floor)", map->TorchCount(), kTorchMaxPerFloor);
}

// Contact damage from a monster: armor, minimum 1, 0.6 s invincibility, knockback away.
bool Player::TakeDamage(int amount, float fromX, float fromZ, const char* source)
{
    if (m_Invincible > 0.0f || IsDead() || m_GodMode)
        return false;

    const int damage = std::max(1, amount - GetArmor());
    m_Hp -= damage;
    m_Invincible = m_InvincibleTime;   // Warrior: 1 s

    // P3: the same shove every time (set, not added: running into a hit no longer cancels it,
    // running away from one no longer doubles it), about 1 tile with the normal friction
    const float dx = m_Position.x - fromX, dz = m_Position.z - fromZ;
    const float len = sqrtf(dx * dx + dz * dz);
    if (len > 0.0001f)
    {
        m_Velocity.x = dx / len * 5.0f;
        m_Velocity.z = dz / len * 5.0f;
    }
    m_HurtFlash = 0.15f;
    Juice::HurtFrom(m_Position.x, m_Position.z, fromX, fromZ);  // red edge flash (the arc toward the attacker is off)
    Input::Rumble(0.7f, 0.25f);                                 // the controller: a hard jolt when hit

    Camera* camera = Manager::GetGameObj<Camera>();
    if (camera)
        Juice::PlayerHurt(m_Position.x, m_Position.z, damage);   // red number, debris, shake

    // Hurt reaction clip, unless a swing is playing: getting hit never cancels your attack
    if (!IsBusyAttacking() && !IsDead())
        PlayAction(Action::Hurt, ClipHurt, 0.55f, false);

    DebugUI::Log("The %s hits you for %d. (HP %d/%d)", Tr(source), damage, std::max(0, m_Hp), m_MaxHp);
    if (IsDead())
    {
        m_KilledBy = source;
        DebugUI::Log("Slain by the %s...", Tr(source));
    }
    return true;
}

// C4: combat XP from kills. Level-ups queue up; each gives +2 max HP and a card pick.
void Player::GainXp(int xp, MonsterType killer)
{
    if (xp <= 0 || IsDead())
        return;
    Cards* cards = Manager::GetGameObj<Cards>();
    m_Xp += xp;
    while (m_Xp >= XpToNextLevel(m_Level))
    {
        m_Xp -= XpToNextLevel(m_Level);
        m_Level++;
        m_MaxHp += 2;
        m_Hp = std::min(m_MaxHp, m_Hp + 2);

        DebugUI::Log("Level %d! (+2 max HP)", m_Level);
        Juice::LevelUp(m_Position.x, m_Position.z, m_Level, false);
        if (cards)
            cards->QueueKillLevelUp(killer, m_Level);   // odds from the monster's card tier
    }
}

// Leech: heal on every kill.
void Player::OnKill()
{
    m_Kills++;
    CurrentRun().kills++;
    if (m_Leech > 0 && !IsDead() && m_Hp < m_MaxHp)
    {
        const int heal = std::min(m_Leech, m_MaxHp - m_Hp);
        m_Hp += heal;
        DebugUI::Log("Leech +%d HP", heal);
        Juice::Heal(m_Position.x, m_Position.z, heal);
    }
}

// One card's effect. Cards.cpp handles the deck; this only changes the player's numbers.
void Player::ApplyCard(CardId id)
{
    switch (id)
    {
    case CardId::HeavyArm:    m_Attack += 1.0f; break;
    case CardId::ToughHide:   m_MaxHp += 6; m_Hp = std::min(m_MaxHp, m_Hp + 6); break;
    case CardId::FleetFoot:   m_Speed *= 1.12f; break;
    case CardId::QuickHands:  m_AttackSpeed += 0.15f; break;
    case CardId::PotionPouch: AddToBagOrDrop(MatId::Potion, 2); break;     // overflow drops at your feet
    case CardId::SecondWind:  m_Hp = m_MaxHp; break;
    case CardId::IronSkin:    m_Armor += 1; break;
    case CardId::Leech:       m_Leech += 2; break;
    case CardId::KeenEdge:    m_Crit += 0.15f; break;
    case CardId::Thorns:      m_Thorns += 4; break;
    case CardId::BroadBlade:  m_Area += 0.2f; break;
    case CardId::Focus:       m_CooldownScale *= 0.8f; break;
    case CardId::Prospector:  m_Luck += 0.12f; break;
    case CardId::BigBomb:     m_Blast *= 1.4f; break;
    case CardId::TwinStrike:  m_Twin += 0.3f; break;
    case CardId::Aftershock:  m_Aftershock += 8.0f; break;
    case CardId::Executioner: m_Executioner = true; break;
    case CardId::Motherlode:
    {
        m_Motherlode = true;
        TileMap* map = Manager::GetGameObj<TileMap>();
        if (map)
            map->SetMotherlode(true);   // takes effect when the next floor is generated
        break;
    }
    case CardId::SwordWave:   m_SwordWave = true; break;
    case CardId::ChainBlast:  m_ChainBlast = true; break;
    case CardId::SplitBolt:   m_SplitBolt = true; break;
    case CardId::VenomBlade:  m_Venom = true; break;
    default: break;
    }
}

void Player::SaveTutorialStart()
{
    TutorialSave& s = m_TutorialSave;
    s.level = m_Level; s.xp = m_Xp; s.maxHp = m_MaxHp; s.armor = m_Armor; s.leech = m_Leech;
    s.thorns = m_Thorns; s.kills = m_Kills; s.blocksBroken = m_BlocksBroken;
    s.attack = m_Attack; s.speed = m_Speed; s.crit = m_Crit; s.attackSpeed = m_AttackSpeed; s.area = m_Area;
    s.cooldownScale = m_CooldownScale; s.luck = m_Luck; s.twin = m_Twin; s.aftershock = m_Aftershock; s.blast = m_Blast;
    s.executioner = m_Executioner; s.motherlode = m_Motherlode; s.swordWave = m_SwordWave;
    s.chainBlast = m_ChainBlast; s.splitBolt = m_SplitBolt; s.venom = m_Venom;
}

void Player::RestoreTutorialStart()
{
    const TutorialSave& s = m_TutorialSave;
    m_Level = s.level; m_Xp = s.xp; m_MaxHp = s.maxHp; m_Armor = s.armor; m_Leech = s.leech;
    m_Thorns = s.thorns; m_Kills = s.kills; m_BlocksBroken = s.blocksBroken;
    m_Attack = s.attack; m_Speed = s.speed; m_Crit = s.crit; m_AttackSpeed = s.attackSpeed; m_Area = s.area;
    m_CooldownScale = s.cooldownScale; m_Luck = s.luck; m_Twin = s.twin; m_Aftershock = s.aftershock; m_Blast = s.blast;
    m_Executioner = s.executioner; m_Motherlode = s.motherlode; m_SwordWave = s.swordWave;
    m_ChainBlast = s.chainBlast; m_SplitBolt = s.splitBolt; m_Venom = s.venom;
    m_Hp = m_MaxHp;
    CurrentRun().kills = 0;             // the death screen counts the real run only
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (map)
        map->SetMotherlode(m_Motherlode);
}

// Q: drink a potion, healing 40% of max HP (rounded up, never above max).
void Player::DrinkPotion()
{
    if (IsDead() || GetPotions() <= 0 || m_Hp >= m_MaxHp)
        return;

    const int heal = std::min(m_MaxHp - m_Hp, (int)ceilf(m_MaxHp * 0.4f));
    m_Hp += heal;
    m_Bag.Take(MatId::Potion, 1);
    DebugUI::Log("You drink a potion. +%d HP (%d left)", heal, GetPotions());
    if (!IsBusyAttacking())
        PlayAction(Action::Drink, ClipDrink, 1.0f, false);
    Juice::Heal(m_Position.x, m_Position.z, heal);
}

// C1: whatever does not fit in the bag lands at the player's feet.
void Player::AddToBagOrDrop(MatId id, int n)
{
    const int left = n - m_Bag.Add(id, n);
    if (left <= 0)
        return;
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
        pickups->DropFromPlayer(id, left, m_Position.x, m_Position.z);
}

void Player::DropBagSlot(int slot)
{
    MatId id;
    int n = 0;
    if (!m_Bag.RemoveSlot(slot, id, n))
        return;
    Pickups* pickups = Manager::GetGameObj<Pickups>();
    if (pickups)
        pickups->DropFromPlayer(id, n, m_Position.x, m_Position.z);
}
