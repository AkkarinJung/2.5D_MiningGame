#pragma once

#include "GameObject.h"
#include "animationModel.h"
#include "ClassData.h"
#include "CardData.h"
#include "Inventory.h"
#include "MonsterData.h"
#include "CraftData.h"
#include "WeaponData.h"
#include <vector>

class Player : public GameObject
{
private:
    Vector3 m_Velocity{ 0.0f, 0.0f, 0.0f }; // tiles per second (y: gravity)


    ID3D11InputLayout* m_VertexLayout;
    ID3D11VertexShader* m_VertexShader;
    ID3D11PixelShader* m_PixelShader;

    GameObject* m_Shadow;           // blob contact shadow under the feet (Shadow.cpp)

    class AnimationModel* m_AnimationModel;
    // Animation: two clips (indices into kPlayerClips in Player.cpp), the one fading out and
    // the one fading in, each with its own time (seconds into the clip) and playback speed.
    int   m_AnimClip = 0;           // fading out
    float m_AnimTime = 0.0f;
    float m_AnimSpeed = 1.0f;
    int   m_NextClip = 0;           // fading in (the one that is "playing")
    float m_NextAnimTime = 0.0f;
    float m_NextAnimSpeed = 1.0f;
    float m_Blend = 1.0f;           // 0 = all m_AnimClip .. 1 = all m_NextClip
    float m_BlendRate = 0.1f;       // blend added per update (from the clip's blend-in time)
    bool  m_AnimAdvanced = false;   // the animation moved on in the last update (smooth drawing)

    // Actions (attack system): a one-shot clip with an optional hit moment. Attacks deal their
    // damage when the clip reaches its hit time, not when the button is pressed.
    enum class Action { None, Attack, Mine, Bolt, Throw, Hurt, Drink, Skill };   // Skill: the class skill's move (no hit)
    Action m_Action = Action::None;
    int   m_ActionClip = -1;
    float m_ActionSpeed1 = 1.0f;    // playback speed before the hit (fast wind-up)
    float m_ActionSpeed2 = 1.0f;    // and after it (follow-through)
    bool  m_HitPending = false;     // the action's hit has not happened yet
    float m_AttackAngle = 0.0f;     // aim taken when the swing started (the hit uses it)
    float m_ActionDamageScale = 1.0f;   // combo finisher bonus
    int   m_Combo = 0;              // next combo swing: 0, 1, 2 = Attack1, 2, 3
    float m_ComboTimer = 0.0f;      // > 0: the next swing continues the combo
    float m_AttackBuffer = 0.0f;    // > 0: an attack press is waiting for the cooldown to end
    float m_SkillBuffer = 0.0f;     // > 0: a class skill press made during hit-stop, used right after
    float m_SlashDir = 1.0f;        // P2: which way the slash arc sweeps (alternates with the combo)
    bool  m_Thrust = false;         // the current attack is a stab (ClipFile::thrust): narrow and longer
    bool  m_SwingCrit = false;      // P2: the last melee swing's main hit was a crit
    // Hold-to-aim throws (MouseAim::Settings::holdToAim): while the key is held the landing
    // area is shown; releasing it throws there
    enum class Aim { None, Bomb, Dynamite };
    Aim   m_Aiming = Aim::None;

    // P4 character template (CharacterData.h)
    class ModelRenderer* m_WeaponModel[9] = {};     // one per WeaponMesh (None has none)
    int   m_LegClip = 1;            // lower-body layer: the clip the legs play (Run)...
    float m_LegTime = 0.0f;         // ...its time in seconds, playback speed...
    float m_LegSpeed = 1.0f;
    float m_LegWeight = 0.0f;       // ...and how much it overrides the hips and legs (0..1)
    float m_WalkPose = 0.0f;        // how much the upper body shows the walk clip (0..1), for walkWeaponRot
    float m_IdlePose = 0.0f;        // how much the upper body shows the idle clip (0..1), for idleWeaponRot
    float m_TurnAngle = 0.0f;       // the yaw the model shows; turns toward m_Facing
    bool  m_SnapTurn = true;        // face m_Facing at once next update (attack start, spawn)
    void DrawWeapons(bool shadow, ID3D11PixelShader* ps = nullptr);  // held weapon on the hand bone (ps: override)
    bool WeaponMatrix(int hand, XMMATRIX& out, bool forTrail = false);   // weapon mesh -> world for one hand (DrawWeapons, GetBlade)

    // P5 character shading: rim light (characterPS), outline, silhouette behind walls
    ID3D11PixelShader*  m_CharacterPS = nullptr;    // pointLitPS + rim light (else m_PixelShader)
    ID3D11PixelShader*  m_FlatPS = nullptr;         // one flat colour (outline, silhouette)
    ID3D11PixelShader*  m_DitherPS = nullptr;       // characterPS through a checker of holes (behind walls)
    ID3D11VertexShader* m_OutlineVS = nullptr;      // skinning + push out along the normal
    ID3D11VertexShader* m_WeaponOutlineVS = nullptr;    // the same for the held weapon (static mesh)
    ID3D11Buffer*       m_CharacterBuffer = nullptr;    // b9, see shader\character.hlsl
    ID3D11RasterizerState*   m_CullFront = nullptr; // outline: only the back shell shows
    ID3D11DepthStencilState* m_StencilWrite = nullptr;  // depth EQUAL -> stencil 1 (player visible here)
    ID3D11DepthStencilState* m_BehindWalls = nullptr;   // depth GREATER where stencil != 1
    void UploadCharacterBuffer(const float flat[4]);

    enum STATE
    {
        STATE_GROUND,
        STATE_ATTACK,

    };

    STATE m_State = STATE_GROUND;
    float m_StateTime = 0.0f;

    bool m_HitStop = false;

    // Mining (M3). Fixed Miner values until classes arrive in M5.
    int   m_PickTier = 0;           // C2: 0 Stone Pick .. 4 Crystal Drill (CraftData.h)
    int   m_ArmorTier = 0;          // C3: 0 No Armor .. 4 Crystal Mail
    int   m_LampTier = 0;           // C3: 0 Old Lantern .. 3 Crystal Lantern
    bool  m_HasLantern = true;      // false only in the tutorial until its lantern (the Old Lantern) is crafted
    int   m_Upgrades[(int)UpgradeId::Count] = {};     // C3: Bigger Bag / Heart Charm / Swift Boots bought
    int   m_Level = 1;              // C4: combat level from monster kills
    int   m_Xp = 0;
    float m_MinePower = 5.0f;       // the class's own mining; GetMinePower() adds the pickaxe bonus
    float m_AttackCooldown = 0.0f;
    Vector3 m_Facing{ 0.0f, 0.0f, 1.0f };

    // Health (M4). Miner values until classes arrive in M5.
    int   m_Hp = 24;
    int   m_MaxHp = 24;
    int   m_Armor = 0;
    float m_Attack = 3.0f;          // base attack: class + Heavy Arm cards (AttackNow adds the weapon)
    float m_Invincible = 0.0f;
    float m_HurtFlash = 0.0f;       // P3: > 0 = the model glows red-white (just got hit)
    bool  m_GodMode = false;
    Inventory m_Bag;            // C1: materials, potions, bombs, torches (starts with 1 potion)
    float m_LampBonus = 0.0f;   // C3: extra lamp radius from the lamp tier
    // P5b lamp sway: the lamp trails the player on a spring and swings past when you stop
    float m_LampX = 0.0f, m_LampZ = 0.0f, m_LampVX = 0.0f, m_LampVZ = 0.0f;
    bool  m_LampReady = false;
    bool  m_LastCrit = false;   // the last RollDamage was a crit (for yellow damage numbers)

    // Class (M5): filled from kClass in Init
    PlayerClass m_Class = PlayerClass::Miner;
    float m_Speed = 4.0f;

    // Weapon (C5): the held weapon decides attack speed, reach, arc, bolts and mining multiplier
    WeaponId m_Weapon = WeaponId::MinerPickaxe;
    bool  m_OwnedWeapons[kWeaponCount] = {};
    float m_AttackRate = 0.4f;      // seconds between swings (the weapon's cooldown)
    float m_AttackRange = 1.15f;
    float m_AttackArc = 1.3f;
    float m_InvincibleTime = 0.6f;
    float m_Crit = 0.0f;
    int   m_ExtraOre = 0;           // C2: Miner trait, +1 ore from every block

    // Skills (M5 step 2)
    float m_SkillTimer = 0.0f;      // > 0: skill on cooldown
    float m_DashTime = 0.0f;        // > 0: Rogue Shadow Dash in progress
    float m_DashAngle = 0.0f;
    int   m_DashId = 0;
    float m_DashDamage = 0.0f;
    float m_DashSpeed = 24.0f;      // C7: tiles per second (Shadow Dash, Lunge, Blizzard Step)
    float m_DashFreeze = 0.0f;      // C7: > 0 = Blizzard Step: freezes each monster passed this long

    // Card modifiers (M5 step 3), changed only by ApplyCard
    float m_AttackSpeed = 1.0f;     // Quick Hands
    float m_Area = 1.0f;            // Broad Blade: reach x area
    float m_CooldownScale = 1.0f;   // Focus
    float m_Luck = 0.0f;            // Prospector
    float m_Twin = 0.0f;            // Twin Strike chance
    float m_TwinTimer = 0.0f;       // > 0: second attack fires when it runs out
    int   m_Leech = 0;              // HP per kill
    int   m_Thorns = 0;             // damage back on contact
    float m_Aftershock = 0.0f;      // damage around broken blocks
    float m_Blast = 1.0f;           // Big Bomb radius scale
    bool  m_Executioner = false;
    bool  m_Motherlode = false;
    bool  m_SwordWave = false;
    bool  m_ChainBlast = false;
    bool  m_SplitBolt = false;
    bool  m_Venom = false;

    // C6 Earth: ore next to a broken block of the same tier breaks veinDelay seconds later
    struct VeinBreak { int x, z, grade; float timer; };
    std::vector<VeinBreak> m_Vein;
    uint32_t m_VeinSeed = 0;        // floor the queue belongs to (a new floor drops it)
    void QueueVein(int x, int z, int grade);
    void UpdateVein(float dt);

    // Run stats for the death screen (M6)
    int   m_Kills = 0;
    int   m_BlocksBroken = 0;

    // The tutorial: level, XP and every number a card or level-up changes, as they were at
    // Play, put back when the tutorial ends (the real run starts from Level 1 with no cards)
    struct TutorialSave
    {
        int   level, xp, maxHp, armor, leech, thorns, kills, blocksBroken;
        float attack, speed, crit, attackSpeed, area, cooldownScale, luck, twin, aftershock, blast;
        bool  executioner, motherlode, swordWave, chainBlast, splitBolt, venom;
    };
    TutorialSave m_TutorialSave{};
    const char* m_KilledBy = "";

    void StartAttack();             // aim, pick the clip (combo swing, mining swing or cast), start it
    void OnActionHit();             // the action's hit moment: damage, bolts, mining
    int  DoAttack(float angle, float damageScale);   // melee swing or bolt(s) toward angle; monsters hit
    void PlayAction(Action action, int clip, float duration, bool snappy);
    void UpdateAction();            // hit moment, playback speed, end of the action
    bool IsBusyAttacking() const { return m_Action == Action::Attack || m_Action == Action::Mine || m_Action == Action::Bolt; }
    void UseSkill();
    float AimAngle(float reach);    // nearest visible monster in reach, else facing
    void  UpdateThrowAim();         // E and the Miner's skill key: start aiming, throw on release
    void  DrawAimPreview();         // the reach and landing circles while a throw is aimed
    float Reach() const { return m_AttackRange * m_Area; }
    float Arc() const;
    // The current attack's hit area: a slash uses Reach / Arc, a thrust a narrow, longer line
    float HitReach() const;
    float HitArc() const;
    float RollDamage(float base);   // crit: double damage
    float AttackNow() const { return m_Attack + kWeapon[(int)m_Weapon].atk; }   // C5: base + weapon


public:
    // Import the model and clips ahead of time (loading screen thread; no Direct3D, see ModelCache)
    static void LoadAssets();

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
    void DrawShadow() override;     // the character model (M8)
    // P5: the parts of the player hidden by walls, as a flat class-coloured silhouette.
    // Manager::Draw calls it after the whole world is drawn (so every wall is in the depth buffer).
    void DrawSilhouette();

    void UpdateGround();
    void UpdateAttack();

    // Fade to clip (index into kPlayerClips) at the given playback speed. A clip already
    // playing only changes speed, unless restart is true (the next swing of the same clip).
    void SetAnimation(int clip, float speed = 1.0f, bool restart = false);
    // C2: the pickaxe. Its tier decides which ore can be mined and adds mining power.
    int  GetPickTier() const { return m_PickTier; }
    void SetPickTier(int tier);

    // C3: crafted gear, upgrades and items
    int  GetArmorTier() const { return m_ArmorTier; }
    void SetArmorTier(int tier);    // raising it adds the max-HP difference to max HP and HP
    int  GetLampTier() const { return m_LampTier; }
    void SetLampTier(int tier);
    bool HasLantern() const { return m_HasLantern; }
    void SetHasLantern(bool has) { m_HasLantern = has; }   // no lantern: no lamp light
    int  GetUpgradeCount(UpgradeId id) const { return m_Upgrades[(int)id]; }
    void ApplyUpgrade(UpgradeId id);
    void ThrowBombItem();           // E: throw a bomb from the bag toward the aim
    void PlaceTorch();              // F: place a torch from the bag at your feet
    // C4: kills give XP; each level-up gives +2 max HP and queues a card pick
    // (rarity from the monster that caused it).
    void GainXp(int xp, MonsterType killer);
    int  GetLevel() const { return m_Level; }
    int  GetXp() const { return m_Xp; }
    float GetMinePower() const;     // (class mining + pickaxe bonus) x weapon mining (x1.5 Earth)
    float GetAttack() const { return AttackNow(); }         // what attacks deal right now
    float GetBaseAttack() const { return m_Attack; }

    // C5: weapons. Each class starts owning and holding its class weapon; crafted weapons stay
    // owned for the run. Equip in the craft menu picks which one is held.
    // VFX (sword): what the swing is doing right now, and where the blade is
    bool IsSwinging() const { return m_Action == Action::Attack; }
    bool IsMiningSwing() const { return m_Action == Action::Mine; }
    bool IsFinisherSwing() const { return m_Action == Action::Attack && m_ActionDamageScale > 1.0f; }
    float GetSlashDir() const { return m_SlashDir; }
    float GetAttackAngle() const { return m_AttackAngle; }
    Vector3 GetFacing() const { return m_Facing; }
    // The held weapon's blade in world space, from the hand bone (last drawn pose): base and
    // tip at heights inner and outer along the weapon mesh (0 = handle end, 1 = tip; above 1
    // reaches past the tip). hand 1 = the left-hand dagger (false unless dual).
    bool GetBlade(int hand, XMFLOAT3& base, XMFLOAT3& tip, float inner = 0.28f, float outer = 1.0f);
    WeaponId GetWeapon() const { return m_Weapon; }
    const WeaponDef& GetWeaponDef() const { return kWeapon[(int)m_Weapon]; }
    bool CanUseWeapon(WeaponId id) const;   // class lock (F1 can ignore it)
    bool OwnsWeapon(WeaponId id) const { return m_OwnedWeapons[(int)id]; }
    void GiveWeapon(WeaponId id) { m_OwnedWeapons[(int)id] = true; }
    bool EquipWeapon(WeaponId id);          // must be owned and usable; restarts the attack timer

    bool TakeDamage(int amount, float fromX, float fromZ, const char* source);// true if it hurt
    void HealFull() { m_Hp = m_MaxHp; }
    // The tutorial: SaveTutorialStart at Play, RestoreTutorialStart when it ends (level, XP, card
    // effects, kills; HP full). The lantern and the bag stay.
    void SaveTutorialStart();
    void RestoreTutorialStart();
    // The tutorial: back on your feet at pos with full HP and 2 s of invincibility
    void Respawn(const Vector3& pos)
    {
        m_Hp = m_MaxHp;
        m_Invincible = 2.0f;
        m_Velocity = Vector3(0.0f, 0.0f, 0.0f);
        SetPosition(pos);
    }
    int  GetHp() const { return m_Hp; }
    int  GetMaxHp() const { return m_MaxHp; }
    bool IsDead() const { return m_Hp <= 0; }
    class AnimationModel* GetAnimationModel() { return m_AnimationModel; }
    bool& GodMode() { return m_GodMode; }
    void AddPotion() { AddToBagOrDrop(MatId::Potion, 1); }
    int  GetPotions() const { return m_Bag.Count(MatId::Potion); }
    void DrinkPotion();

    // C1: the bag
    Inventory& GetBag() { return m_Bag; }
    const Inventory& GetBag() const { return m_Bag; }
    // Put n in the bag; whatever does not fit drops at the player's feet.
    void AddToBagOrDrop(MatId id, int n);
    // Empty bag slot i onto the floor (not picked up again until the player steps away).
    void DropBagSlot(int slot);

    PlayerClass GetClass() const { return m_Class; }
    bool LastAttackWasCrit() const { return m_LastCrit; }

    // Mine the block on (x, z) with this power; handles "too hard", logging and XP.
    void MineTile(int x, int z, float power, bool pickSwing = false);   // pickSwing: a pickaxe swing (ore sparks)
    float GetSkillTimer() const { return m_SkillTimer; }
    float GetSkillCooldown() const { return kClass[(int)m_Class].skillCooldown * m_CooldownScale; }

    // C7: helpers for weapon skills (WeaponSkills.cpp)
    float RollSkillDamage(float scale) { return RollDamage(AttackNow() * scale); }    // one crit roll
    float AimAt(float reach) { return AimAngle(reach); }        // nearest visible monster, else facing
    // A skill's move: plays clip (a Clip from CharacterData.h) as an action with no hit of its
    // own (the skill's effect is already done), sped up to last about duration seconds
    void PlaySkillMove(int clip, float duration);
    // Targeted throws: the mouse point clamped to reach (turns the player to it), or with the
    // keyboard (or useMouse false) autoDistance toward the auto-aim target. Returns the angle;
    // distance is how far from the player.
    float AimPoint(float reach, float autoDistance, float& distance, bool useMouse = true);
    // The same point as a spot on the floor, pulled back to the last free spot before a wall,
    // so throws never hop over walls.
    void  ThrowTarget(float reach, float autoDistance, float& tx, float& tz, bool useMouse = true);
    float GetArea() const { return m_Area; }                    // Broad Blade
    float GetBlastScale() const { return m_Blast; }             // Big Bomb
    float GetCooldownScale() const { return m_CooldownScale; }  // Focus
    bool  IsDashing() const { return m_DashTime > 0.0f; }
    // One dash routine for Shadow Dash and the dash skills: freezeSeconds > 0 freezes the
    // monsters passed instead of cutting them (Blizzard Step).
    void StartDash(float angle, float time, float speed, float damage, float freezeSeconds, float invincible);
    // Blink: jump up to distance tiles along angle, to the last free spot before a wall or block.
    void Blink(float angle, float distance, float invincible);
    void BlinkTarget(float angle, float distance, float& x, float& z) const;   // where Blink would land

    // Cards
    void ApplyCard(CardId id);
    void OnKill();                  // Leech
    float GetLuck() const { return m_Luck; }
    int  GetThorns() const { return m_Thorns; }
    int  GetArmor() const;          // C3: armor tier + Iron Skin cards
    float GetCrit() const { return m_Crit + kWeapon[(int)m_Weapon].crit; }     // C5: + weapon crit
    bool IsExecutioner() const { return m_Executioner; }
    bool HasVenom() const { return m_Venom; }

    // Run stats / floors
    void Heal(int amount) { m_Hp = std::min(m_MaxHp, m_Hp + amount); }
    int  GetKills() const { return m_Kills; }
    int  GetBlocksBroken() const { return m_BlocksBroken; }
    const char* GetKilledBy() const { return m_KilledBy; }
};

