#include "main.h"
#include "renderer.h"
#include "Player.h"
//#include "modelRenderer.h"
#include "animationModel.h"
#include "input.h"
#include "Collision.h"

#include "Manager.h"
#include "Camera.h"
#include "audio.h"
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
#include "Tree.h"
#include "Box.h"
#include "Shadow.h"

#include "TileMap.h"
#include "OreData.h"
#include "CraftData.h"
#include "Crafting.h"
#include "ElementData.h"
#include "Elements.h"
#include "MouseAim.h"

#include "ModelCache.h"
#include <random>

// The player's model and clips. Init loads them; LoadAssets imports the same files ahead of
// time on the loading screen's thread, so Init only has to take them (ModelCache).
namespace
{
    const char* const kPlayerModel = "asset\\model\\Miner\\Neutral_Idle.fbx";
    struct ClipFile { const char* file; const char* name; };
    const ClipFile kPlayerClips[] =
    {
        { "asset\\model\\Miner\\Neutral_Idle.fbx",          "Idle" },
        { "asset\\model\\Miner\\Standing_Walk_Forward.fbx", "Run" },
        { "asset\\model\\Miner\\Neutral_Idle.fbx",          "Attack" },
    };
}

void Player::LoadAssets()
{
    ModelCache::Preload(kPlayerModel, ModelCache::kModelFlags);
    for (const ClipFile& clip : kPlayerClips)
        ModelCache::Preload(clip.file, ModelCache::kAnimationFlags);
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
    m_AnimationModel->Load(kPlayerModel);
    m_AnimationModel->SetTargetHeight(1.00f);   // player height in world units, any model

    for (const ClipFile& clip : kPlayerClips)
        m_AnimationModel->LoadAnimation(clip.file, clip.name);

    m_AnimationName = "Idle";
    m_NextAnimationName = "Idle";

    // シェーダー読込
    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout,
        "shader\\pointLitVS.cso");

    Renderer::CreatePixelShader(&m_PixelShader,
        "shader\\pointLitPS.cso");

    //BGM
    m_JumpSE = AddGameComponent<Audio>(this);
    m_JumpSE->Load("asset\\Audio\\wan.wav");

    m_Child = Manager::AddGameObj<GameObject>();
    m_Child->SetParent(this);
    m_Child->SetPosition({ 0.0f,2.0f,0.0f });

    //ModelRenderer* childModel = m_Child->AddGameComponent<ModelRenderer>(m_Child);
    //childModel->Load("asset\\model\\Rabbit\\rabbit_1.obj");
    m_Shadow = Manager::AddGameObj<Shadow>();
    m_Shadow->SetScale({ 0.4f, 0.4f, 0.4f });
}

void Player::Uninit()
{
    m_VertexLayout->Release();
    m_VertexShader->Release();
    m_PixelShader->Release();

    GameObject::Uninit();
}

void Player::Update()
{
    m_AnimAdvanced = false;

    // Mouse aim: where the cursor meets the floor, and the ring that marks it (also while paused)
    MouseAim::Update();
    MouseAim::DrawMarker();

    // Lamp (M7): the light the player carries, with a slight flicker. Added before the
    // pause check so the dungeon stays lit while a card pick or prompt is open.
    {
        const Lighting::Settings& ls = Lighting::GetSettings();
        Lighting::SetFocus(m_Position.x, m_Position.z);
        if (!Lighting::IsTown())        // daylight in the town (floor 0): lamp off, no lamp shadows
            Lighting::SetLamp(m_Position.x, 1.7f, m_Position.z, ls.lampRadius + m_LampBonus, 0xffb866,
                ls.lampIntensity * Lighting::Flicker(0.0f));   // light 0, casts shadows

        // Fog of war: you see a little further than your lamp reaches (lamp radius + 2)
        TileMap* map = Manager::GetGameObj<TileMap>();
        if (map)
            map->UpdateVisibility(m_Position.x, m_Position.z, ls.lampRadius + m_LampBonus + ls.viewExtra);
    }

    if (GamePaused())
        return;     // card pick open: freeze in place

    Vector3 oldPosition = m_Position;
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
    m_Invincible -= dt;
    m_SkillTimer -= dt;
    UpdateVein(dt);                     // C6: Earth vein breaks

    if (m_TwinTimer > 0.0f)
    {
        m_TwinTimer -= dt;
        if (m_TwinTimer <= 0.0f && !IsDead())
            DoAttack();             // Twin Strike: the second attack, 0.1 s later
    }

    Vector3 rot = m_Child->GetRotation();
    rot.y += 1.0f * dt;
    m_Child->SetRotation(rot);

    bool oldGround = m_Ground;
    m_Ground = false;

    m_Rotation.y = atan2f(m_Facing.x, m_Facing.z);   // face the last move direction

    //return scale to original
    //m_Scale.x += (1.0f - m_Scale.x) * 0.1f;
    //m_Scale.y += (1.0f - m_Scale.y) * 0.1f;
    //m_Scale.z += (1.0f - m_Scale.z) * 0.1f;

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
        m_Ground = true;
    }

    auto trees = Manager::GetGameObjs<Tree>();
    for (auto tree : trees)
    {
        Vector3 treePos = tree->GetPosition();
        Vector3 playerPos = m_Position;

        treePos.y = 0.0f;
        playerPos.y = 0.0f;

        Vector3 dir = playerPos - treePos;
        float length = VectorMag(dir);
        if (length < 1.4f)
        {
            dir /= length;
            dir *= 1.4f - length;

            m_Position += dir;
        }
    }


    auto boxes = Manager::GetGameObjs<Box>();
    for (auto box : boxes)
    {
        Vector3 boxPosition = box->GetPosition();
        Vector3 boxScale = box->GetScale();

        if (boxPosition.x - boxScale.x < m_Position.x &&
            m_Position.x < boxPosition.x + boxScale.x &&
            boxPosition.z - boxScale.z < m_Position.z &&
            m_Position.z < boxPosition.z + boxScale.z)
        {
            if (boxPosition.y + boxScale.y < m_Position.y &&
                m_Position.y < boxPosition.y + boxScale.y * 2.0f)
            {
                //上面に衝突 top of the box
                m_Position.y = boxPosition.y + boxScale.y * 2.0f;
                m_Velocity.y = 0.0f;
                m_Ground = true;
            }
            else if (boxPosition.y - boxScale.y < m_Position.y &&
                m_Position.y < boxPosition.y + boxScale.y)
            {
                //側面に衝突
                m_Position.x = oldPosition.x;
                m_Position.z = oldPosition.z;
                m_Velocity.x = 0.0f;
                m_Velocity.z = 0.0f;
            }
        }
    }

    if (m_Ground)
    {
        //m_MoveAnimation += VectorMag(m_Velocity) * dt;
        //m_Scale.y += sinf(m_MoveAnimation * 3.0f) * 0.03f;
    }

    Vector3 shadowPos = m_Position;
    shadowPos.y = 0.01f;
    m_Shadow->SetPosition(shadowPos);

    if (!m_HitStop)
    {
        m_AnimAdvanced = true;
        m_AnimationFrame++;
        m_NextAnimationFrame++;
        m_Blend += 0.1f;
        if (m_Blend > 1.0f)
            m_Blend = 1.0f;
    }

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

    const float length = VectorMag(input);
    const bool move = length > 0.0f;
    if (move)
    {
        input /= length;                        // diagonals are not faster
        m_Velocity += input * (m_Speed * 5.0f * dt);   // friction is 5/s, so top speed = m_Speed
        m_Facing = input;
    }

    // Facing: the move direction. While an attack is playing with mouse aim, face the cursor
    // instead (you can walk backwards while swinging); when the attack ends, back to the move direction.
    float mouseX, mouseZ;
    if (m_State == STATE_ATTACK && MouseAim::Active() && MouseAim::GetPoint(mouseX, mouseZ) && m_DashTime <= 0.0f)
    {
        const float dx = mouseX - m_Position.x, dz = mouseZ - m_Position.z;
        const float d = sqrtf(dx * dx + dz * dz);
        if (d > 0.05f)
            m_Facing = Vector3(dx / d, 0.0f, dz / d);
    }

    if (m_State == STATE_GROUND)
        SetAnimation(move ? "Run" : "Idle");

    if (Input::GetKeyTrigger('Q'))
        DrinkPotion();
    if (Input::GetKeyTrigger('E'))
        ThrowBombItem();                // C3: crafted bombs
    if (Input::GetKeyTrigger('F'))
        PlaceTorch();                   // C3: crafted torches

    // Hold J or Space to attack; the cooldown sets the pace
    // Hold left click too (clicks on ImGui windows never count: see Input)
    if ((Input::GetKeyPress('J') || Input::GetKeyPress(VK_SPACE) || Input::GetKeyPress(VK_LBUTTON)) &&
        m_AttackCooldown <= 0.0f && m_DashTime <= 0.0f)
    {
        m_State = STATE_ATTACK;
        m_StateTime = 0.0f;
        m_AttackCooldown = m_AttackRate / m_AttackSpeed;   // Quick Hands
        Attack();
    }

    // K or Shift: class skill
    if ((Input::GetKeyTrigger('K') || Input::GetKeyTrigger(VK_SHIFT) || Input::GetKeyTrigger(VK_RBUTTON)) &&
        m_SkillTimer <= 0.0f && m_DashTime <= 0.0f)
        UseSkill();
}

void Player::UpdateAttack()
{
    const float dt = 1.0f / 60.0f;

    UpdateGround();             // you can still walk while swinging
    SetAnimation("Attack");

    m_StateTime += dt;
    if (m_StateTime >= m_AttackRate / m_AttackSpeed)
        m_State = STATE_GROUND;
}

void Player::Draw()
{
    if (m_Invincible > 0.0f && m_DashTime <= 0.0f && !IsDead() && ((int)(m_Invincible * 14.0f) % 2) == 1)
        return;

    // 入力レイアウト設定
    Renderer::GetDeviceContext()->IASetInputLayout(m_VertexLayout);

    // シェーダ設定
    Renderer::GetDeviceContext()->VSSetShader(m_VertexShader, NULL, 0);
    Renderer::GetDeviceContext()->PSSetShader(m_PixelShader, NULL, 0);

    const float between = m_AnimAdvanced ? Manager::GetRenderAlpha() : 0.0f;
    const float blend = std::min(1.0f, m_Blend + (m_Blend < 1.0f ? 0.1f * between : 0.0f));
    m_AnimationModel->Update(m_AnimationName.c_str(), (float)m_AnimationFrame + between,
        m_NextAnimationName.c_str(), (float)m_NextAnimationFrame + between, blend);
    GameObject::Draw();
}

// Shadow pass (M8): the character model, depth only. Uses last frame's animated pose.
void Player::DrawShadow()
{
    if (ShadowMap::IsLampPass())
        return;     // the lamp is inside the player: the player must not shadow its own lamp

    if (m_Invincible > 0.0f && m_DashTime <= 0.0f && !IsDead() && ((int)(m_Invincible * 14.0f) % 2) == 1)
        return;     // blinking: no shadow on the hidden frames either

    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(nullptr, NULL, 0);
    Renderer::SetWorldMatrix(GetMatrx());
    m_AnimationModel->Draw();
}

void Player::SetAnimation(const char* AnimationName)
{
    if (m_NextAnimationName != AnimationName)
    {
        m_AnimationName = m_NextAnimationName;
        m_AnimationFrame = m_NextAnimationFrame;

        m_NextAnimationName = AnimationName;
        m_NextAnimationFrame = 0;

        m_Blend = 0.0f;
    }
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

float Player::Arc() const
{
    // Broad Blade widens the swing a little too, up to 1.4 pi
    return std::min(XM_PI * 1.4f, m_AttackArc * (1.0f + (m_Area - 1.0f) * 0.6f));
}

// One attack, plus a Twin Strike roll for a second one 0.1 s later.
void Player::Attack()
{
    DoAttack();
    static std::mt19937 rng(std::random_device{}());
    if (m_Twin > 0.0f && std::uniform_real_distribution<float>(0.0f, 1.0f)(rng) < m_Twin)
        m_TwinTimer = 0.1f;
}

// C5: bolt weapons fire a bolt (three with Split Bolt); melee weapons swing at monsters and
// blocks in the arc (plus a slash wave with Sword Wave or the Crystal Blade, and the Thunder
// Hammer's shockwave 1.1 tiles ahead).
void Player::DoAttack()
{
    const WeaponDef& w = GetWeaponDef();
    const uint32_t rgb = w.elem == Elem::None ? 0xb090ff : kElem[(int)w.elem].color;   // no element: violet
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();

    if (w.bolt)
    {
        const float angle = AimAngle(7.0f);
        if (projectiles)
        {
            const int shots = m_SplitBolt ? 3 : 1;          // Split Bolt fans any bolt weapon into 3
            const float spread[3] = { 0.0f, -0.28f, 0.28f };
            for (int k = 0; k < shots; k++)
                projectiles->FireBolt(m_Position.x, m_Position.z, angle + spread[k], RollDamage(AttackNow()),
                    GetMinePower(), w.boltSpeed, w.pierce, w.burst, rgb);
        }
        return;
    }

    const float facing = AimAngle(Reach() + 1.3f);

    Monsters* monsters = Manager::GetGameObj<Monsters>();
    if (monsters)
        monsters->HitInArc(m_Position.x, m_Position.z, facing, Reach(), Arc(), RollDamage(AttackNow()));

    if ((m_SwordWave || w.wave) && projectiles)
        projectiles->FireWave(m_Position.x, m_Position.z, facing,
            RollDamage(ceilf(AttackNow() * 0.7f)), GetMinePower() * 0.5f);

    if (w.shock > 0.0f && projectiles)      // Thunder Hammer: shockwave 1.1 tiles ahead, 50% damage
        projectiles->SoftBlast(m_Position.x + cosf(facing) * 1.1f, m_Position.z + sinf(facing) * 1.1f,
            w.shock, RollDamage(ceilf(AttackNow() * 0.5f)), rgb);

    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    int hits[16];
    const int count = map->BlocksInArc(m_Position.x, m_Position.z, facing, Reach(), Arc(), hits, 16);
    for (int k = 0; k < count; k++)
        MineTile(hits[k] % TileMap::W, hits[k] / TileMap::W, GetMinePower());
}

// K / Shift: the class skill, then its cooldown.
void Player::UseSkill()
{
    if (IsDead())
        return;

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
        DebugUI::Log("Whirlwind!");
        break;
    }
    case PlayerClass::Miner:        // Dynamite: thrown 3.4 tiles, radius 1.9, 3x attack and mining
    {
        const float angle = AimAngle(5.0f);
        if (projectiles)
            projectiles->ThrowBomb(x, z, x + cosf(angle) * 3.4f, z + sinf(angle) * 3.4f,
                1.9f * m_Blast, RollDamage(AttackNow() * 3.0f), GetMinePower() * 3.0f);   // Big Bomb: x1.4 radius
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
        Lighting::Flash(x, 1.2f, z, 6.0f, 0x6fdcea, 4.0f);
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
void Player::MineTile(int x, int z, float power)
{
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    const MineResult result = map->MineBlock(x, z, power, m_PickTier);
    if (!result.hit)
        return;

    const uint32_t oreRgb = OreRgb(result.grade);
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
// C5: times the held weapon's mining multiplier (Thunder Hammer x2.0 ... Venom Blowgun x0.4)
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

void Player::Blink(float angle, float distance, float invincible)
{
    const TileMap* map = Manager::GetGameObj<TileMap>();
    if (!map)
        return;
    // Walk forward in small steps; stop at the first step that would touch a wall or block
    const float dx = cosf(angle), dz = sinf(angle);
    float x = m_Position.x, z = m_Position.z;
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

// E: a crafted bomb, thrown 3.4 tiles toward the aim. Shares Dynamite's projectile:
// radius 1.5 x Big Bomb, damage 2x attack, mining 2x.
void Player::ThrowBombItem()
{
    if (IsDead() || m_Bag.Count(MatId::Bomb) <= 0)
        return;
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    if (!projectiles)
        return;
    m_Bag.Take(MatId::Bomb, 1);
    const float angle = AimAngle(5.0f);
    const float x = m_Position.x, z = m_Position.z;
    projectiles->ThrowBomb(x, z, x + cosf(angle) * kBombThrowRange, z + sinf(angle) * kBombThrowRange,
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

    const float dx = m_Position.x - fromX, dz = m_Position.z - fromZ;
    const float len = sqrtf(dx * dx + dz * dz);
    if (len > 0.0001f)
    {
        m_Velocity.x += dx / len * 6.0f;
        m_Velocity.z += dz / len * 6.0f;
    }

    Camera* camera = Manager::GetGameObj<Camera>();
    if (camera)
        Juice::PlayerHurt(m_Position.x, m_Position.z, damage);   // red number, debris, shake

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

// Q: drink a potion, healing 40% of max HP (rounded up, never above max).
void Player::DrinkPotion()
{
    if (IsDead() || GetPotions() <= 0 || m_Hp >= m_MaxHp)
        return;

    const int heal = std::min(m_MaxHp - m_Hp, (int)ceilf(m_MaxHp * 0.4f));
    m_Hp += heal;
    m_Bag.Take(MatId::Potion, 1);
    DebugUI::Log("You drink a potion. +%d HP (%d left)", heal, GetPotions());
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
