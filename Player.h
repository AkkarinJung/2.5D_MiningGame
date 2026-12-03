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
    Vector3 m_Velocity{ 0.0f, 0.0f, 0.0f }; //???x


    ID3D11InputLayout* m_VertexLayout;
    ID3D11VertexShader* m_VertexShader;
    ID3D11PixelShader* m_PixelShader;

    bool m_Ground = true;
    float m_MoveAnimation = 0.0f;
    class Audio* m_JumpSE;

    GameObject* m_Child;
    GameObject* m_Shadow;

    class AnimationModel* m_AnimationModel;
    int m_AnimationFrame = 0;
    std::string m_AnimationName;

    int m_NextAnimationFrame = 0;
    std::string m_NextAnimationName;

    float m_Blend = 0.0f;
    bool  m_AnimAdvanced = false;   // the animation moved on in the last update (smooth drawing)

    enum STATE
    {
        STATE_GROUND,
        STATE_ATTACK,

    };

    STATE m_State = STATE_GROUND;
    float m_StateTime = 0.0f;

    bool m_Hit = false;
    bool m_HitStop = false;

    // Mining (M3). Fixed Miner values until classes arrive in M5.
    int   m_PickTier = 0;           // C2: 0 Stone Pick .. 4 Crystal Drill (CraftData.h)
    int   m_ArmorTier = 0;          // C3: 0 No Armor .. 4 Crystal Mail
    int   m_LampTier = 0;           // C3: 0 Old Lantern .. 3 Crystal Lantern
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
    bool  m_GodMode = false;
    Inventory m_Bag;            // C1: materials, potions, bombs, torches (starts with 1 potion)
    float m_LampBonus = 0.0f;   // C3: extra lamp radius from the lamp tier
    bool  m_LastCrit = false;   // the last RollDamage was a crit (for yellow damage numbers)

    // Class (M5): filled from kClass in Init
    PlayerClass m_Class = PlayerClass::Miner;
    float m_Speed = 4.0f;

    // Weapon (C5): the held weapon decides attack speed, reach, arc, bolts and mining multiplier
    WeaponId m_Weapon = WeaponId::MinerMattock;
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
    const char* m_KilledBy = "";

    void Attack();                  // DoAttack + Twin Strike roll
    void DoAttack();                // melee swing or Mage bolt(s)
    void UseSkill();
    float AimAngle(float reach);    // nearest visible monster in reach, else facing
    float Reach() const { return m_AttackRange * m_Area; }
    float Arc() const;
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

    void UpdateGround();
    void UpdateAttack();

    void SetAnimation(const char* AnimationName);
    // C2: the pickaxe. Its tier decides which ore can be mined and adds mining power.
    int  GetPickTier() const { return m_PickTier; }
    void SetPickTier(int tier);

    // C3: crafted gear, upgrades and items
    int  GetArmorTier() const { return m_ArmorTier; }
    void SetArmorTier(int tier);    // raising it adds the max-HP difference to max HP and HP
    int  GetLampTier() const { return m_LampTier; }
    void SetLampTier(int tier);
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
    WeaponId GetWeapon() const { return m_Weapon; }
    const WeaponDef& GetWeaponDef() const { return kWeapon[(int)m_Weapon]; }
    bool CanUseWeapon(WeaponId id) const;   // class lock (F1 can ignore it)
    bool OwnsWeapon(WeaponId id) const { return m_OwnedWeapons[(int)id]; }
    void GiveWeapon(WeaponId id) { m_OwnedWeapons[(int)id] = true; }
    bool EquipWeapon(WeaponId id);          // must be owned and usable; restarts the attack timer

    bool TakeDamage(int amount, float fromX, float fromZ, const char* source);// true if it hurt
    void HealFull() { m_Hp = m_MaxHp; }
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
    void MineTile(int x, int z, float power);
    float GetSkillTimer() const { return m_SkillTimer; }
    float GetSkillCooldown() const { return kClass[(int)m_Class].skillCooldown * m_CooldownScale; }

    // C7: helpers for weapon skills (WeaponSkills.cpp)
    float RollSkillDamage(float scale) { return RollDamage(AttackNow() * scale); }    // one crit roll
    float AimAt(float reach) { return AimAngle(reach); }        // nearest visible monster, else facing
    float GetArea() const { return m_Area; }                    // Broad Blade
    float GetBlastScale() const { return m_Blast; }             // Big Bomb
    float GetCooldownScale() const { return m_CooldownScale; }  // Focus
    bool  IsDashing() const { return m_DashTime > 0.0f; }
    // One dash routine for Shadow Dash and the dash skills: freezeSeconds > 0 freezes the
    // monsters passed instead of cutting them (Blizzard Step).
    void StartDash(float angle, float time, float speed, float damage, float freezeSeconds, float invincible);
    // Blink: jump up to distance tiles along angle, to the last free spot before a wall or block.
    void Blink(float angle, float distance, float invincible);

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

