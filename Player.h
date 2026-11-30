#pragma once

#include "GameObject.h"
#include "animationModel.h"
#include "ClassData.h"
#include "CardData.h"
#include "Inventory.h"
#include "MonsterData.h"
#include "CraftData.h"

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
    float m_Attack = 3.0f;
    float m_Invincible = 0.0f;
    bool  m_GodMode = false;
    Inventory m_Bag;            // C1: materials, potions, bombs, torches (starts with 1 potion)
    float m_LampBonus = 0.0f;   // C3: extra lamp radius from the lamp tier
    bool  m_LastCrit = false;   // the last RollDamage was a crit (for yellow damage numbers)

    // Class (M5): filled from kClass in Init
    PlayerClass m_Class = PlayerClass::Miner;
    float m_Speed = 4.0f;
    float m_AttackRate = 0.4f;      // seconds between swings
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


public:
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
    float GetMinePower() const;     // class mining + pickaxe bonus
    float GetAttack() const { return m_Attack; }

    bool TakeDamage(int amount, float fromX, float fromZ, const char* source);// true if it hurt
    void HealFull() { m_Hp = m_MaxHp; }
    int  GetHp() const { return m_Hp; }
    int  GetMaxHp() const { return m_MaxHp; }
    bool IsDead() const { return m_Hp <= 0; }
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

    // Cards
    void ApplyCard(CardId id);
    void OnKill();                  // Leech
    float GetLuck() const { return m_Luck; }
    int  GetThorns() const { return m_Thorns; }
    int  GetArmor() const;          // C3: armor tier + Iron Skin cards
    float GetCrit() const { return m_Crit; }
    bool IsExecutioner() const { return m_Executioner; }
    bool HasVenom() const { return m_Venom; }

    // Run stats / floors
    void Heal(int amount) { m_Hp = std::min(m_MaxHp, m_Hp + amount); }
    int  GetKills() const { return m_Kills; }
    int  GetBlocksBroken() const { return m_BlocksBroken; }
    const char* GetKilledBy() const { return m_KilledBy; }
};

