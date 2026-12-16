#pragma once
// Monsters: every monster on the floor as plain structs in one vector.
// Sleep until they see the player, then chase along a shared distance map
// (breadth-first search from the player's tile) so they find their way around walls.
// Floor potions and potion drops live in Pickups (C1).
// C6: every player hit carries the held weapon's element: weakness multipliers and status
// effects (burn, chill/freeze, shock chains, poison, earth stagger) are applied in Damage.

#include "GameObject.h"
#include "renderer.h"
#include "MonsterData.h"
#include "Blend.h"
#include <vector>
#include <random>

class TileMap;
class AnimationModel;

struct Monster
{
    MonsterType type = MonsterType::Slime;
    uint32_t uid = 0;                   // unique per spawn (effects that follow a monster find it by this)
    bool  awake = false;
    float x = 0.0f, z = 0.0f;
    float velX = 0.0f, velZ = 0.0f;     // hop / wander velocity
    float knockX = 0.0f, knockZ = 0.0f;
    float hp = 1.0f, maxHp = 1.0f;
    int   attack = 1;
    float flash = 0.0f;                 // > 0: drawn white (just got hit)
    float punch = 0.0f;                 // P2 hit reaction: 1 on a hit, springs back to 0 (squash + tilt)
    float punchX = 0.0f, punchZ = 0.0f; // direction the hit pushed it (away from the attacker)
    // P3 telegraphed attacks (every type but the brute, which has its own charge):
    // ready -> wind-up (stops, crouches, glows red) -> lunge (the only time it hurts) -> recover
    uint8_t atk = 0;                    // AtkReady / AtkWindUp / AtkLunge / AtkRecover (Monsters.cpp)
    float atkTimer = 0.0f;              // time left in the current step (when ready: cooldown)
    float atkAngle = 0.0f;              // locked when the wind-up starts: step aside to dodge
    uint8_t atkMove = 0;                // this wind-up ends in: 0 its lunge or burst, 1 its shot
    uint8_t atkAgain = 0;               // 1: this lunge is the goblin's second
    float timer = 0.0f;                 // slime hop timer
    float phase = 0.0f;                 // bat zigzag phase
    uint8_t state = 0;                  // brute: BruteWalk / BruteWindUp / BruteCharge / BruteRest
    float stateTimer = 0.0f;
    float chargeAngle = 0.0f;
    float slow = 0.0f;                  // > 0: Frost Nova slow (30% speed)
    int   lastHitId = -1;               // last dash / slash wave / piercing bolt that hit this monster
    float poison = 0.0f;                // > 0: poisoned (Venom Blade or Venom weapons), ticks every 0.5 s
    float poisonTick = 0.0f;
    int   poisonBonus = 0;              // C6: Venom weapons add ceil(attack x 0.2) to each tick
    bool  venomMarked = false;          // C6: poisoned by a Venom weapon: drops its table twice

    // C6: element status effects
    float burn = 0.0f;                  // > 0: burning, ticks every burnTick seconds
    float burnTick = 0.0f;
    int   burnBase = 0;                 // tick damage before fire resistance
    int   chill = 0;                    // frost stacks; freezeStacks of them freeze
    float chillTimer = 0.0f;            // stacks reset when it runs out
    float frozen = 0.0f;                // > 0: frozen solid: no movement, no contact damage
    float stun = 0.0f;                  // > 0: staggered (earth) or stunned (C7 skills): no movement
    float shocked = 0.0f;               // > 0: just hit by shock: crackles (VFX only)
    float fade = 0.0f;                  // fog-of-war polish: 0..1, fades in / out of sight (drawn while > 0)
    bool  faceLeft = false;             // moving or looking left (the art is mirrored to match)
    uint8_t view = 0;                   // Chomp Bomb: 0 front, 1 side, 2 back (which way it walks)
    // Gloamleaf Witch (the boss): state = her move (Monsters.cpp WitchState), stateTimer = time in it
    uint8_t clip = 0;                   // her animation clip (WitchClip) and facing (0 S .. 7 SW)
    uint8_t dir = 0;
    float clipT = 0.0f;                 // seconds into the clip (already scaled by the move's speed)
    bool  cueDone = false;              // the move's hit / cast moment has happened
    bool  enraged = false;              // phase 2 (below half HP)
    float healCool = 0.0f;              // Wildflower mend cooldown
    float hurtT = 0.0f;                 // > 0: flinching (hurt clip)
    // Monsters drawn with a 3D model: which way the model faces (radians about y, 0 = +z) and its
    // clips (Monsters.cpp ModelClip: idle, walk, attack): the one playing, the one it blends from,
    // their times in seconds (already speed-scaled) and the blend (0 -> 1 over 0.15 s)
    float yaw = 0.0f;
    uint8_t mClip = 0, mPrev = 0;
    float mClipT = 0.0f, mPrevT = 0.0f;
    float mBlend = 1.0f;
    bool  mWind = false;                // was winding up last update (a new wind-up restarts the attack clip)
    float mHop = 0.0f;                  // slime: > 0 = it just hopped, the seconds until its next hop
                                        // (the walk clip, its bounce, restarts to fit that hop)
    float mRate = 1.0f;                 // slime: how fast the walk clip plays (one bounce per hop)

    BlendPos blend;                     // smooth drawing between updates
};

// P5b: a killed monster's sprite, kept for a moment so it can burn away (death dissolve)
struct MonsterCorpse
{
    MonsterType type;
    float x, y, z;
    float fade;                         // fog-of-war brightness when it died
    int   frame;                        // animation frame it died in (see FrameFor)
    bool  mirror;                       // drawn mirrored when it died
    float hold;                         // the witch: seconds of her death clip before she dissolves
    float holdT;                        // seconds into the death clip
    uint8_t dir;                        // the witch's facing
    float t;                            // 0 -> 1 over Juice dissolveTime
    float yaw;                          // a 3D model: its facing, clip and clip time when it died
    uint8_t mClip;
    float mClipT;
};

class Monsters : public GameObject
{
private:
    std::vector<Monster> m_List;
    std::vector<MonsterCorpse> m_Corpses;
    std::vector<int> m_Flow;            // steps to the player's tile (-1 = unreachable)
    std::mt19937 m_Rng;

    uint32_t m_Seed = 0;                // floor currently populated
    uint32_t m_NextUid = 1;             // the next Monster::uid (0 = none)
    int m_FloorNo = 0;
    int m_FlowTile = -1;                // player tile the flow map was built from
    int m_FlowBlocks = -1;              // blocks left when it was built
    float m_SpawnTimer = 0.0f;
    float m_Time = 0.0f;
    bool  m_Frozen = false;
    int   m_NextHitId = 0;

    // One quad per monster type, animation frame and mirroring (no, yes), UVs into m_Atlas.
    // 8 frames from the type's atlas row; the Chomp Bomb has 20 (front, side, back, and the fuse
    // face front and side, x 4).
    static const int kMaxFrames = 20;
    ID3D11Buffer* m_FrameVB[kMonsterTypeCount][kMaxFrames][2] = {};
    ID3D11Buffer* m_BarVB = nullptr;    // plain quad (-0.5..0.5, 0..1) for the HP bars
    // The attack warnings on the floor: triangles built each update, drawn before the sprites
    static const int kWarnMaxVerts = 16384;
    std::vector<VERTEX_3D> m_WarnVerts;
    ID3D11Buffer* m_WarnVB = nullptr;
    // The Gloamleaf Witch: her own texture (8 clips x 8 facings, up to 10 frames) and one dynamic
    // quad whose UVs are written before each draw
    ID3D11ShaderResourceView* m_WitchTex = nullptr;
    ID3D11Buffer* m_WitchVB = nullptr;
    // Starfall: stars falling on marked spots
    struct Star { float x, z, t; int damage; };
    std::vector<Star> m_Stars;
    bool m_BossMet = false;             // the boss intro has played on this floor
    ID3D11InputLayout* m_VertexLayout = nullptr;
    ID3D11VertexShader* m_VertexShader = nullptr;
    ID3D11PixelShader* m_PixelShader = nullptr;
    ID3D11InputLayout*  m_LitLayout = nullptr;      // M7: sprites lit by the lamp and crystals
    ID3D11VertexShader* m_LitVS = nullptr;
    ID3D11PixelShader*  m_LitPS = nullptr;
    ID3D11PixelShader*  m_ShadowPS = nullptr;
    ID3D11PixelShader*  m_DissolvePS = nullptr;     // P5b: pointLitPS that eats the sprite in pixel noise       // M8: alpha-tested depth for sprite shadows
    ID3D11ShaderResourceView* m_Atlas = nullptr;   // Lantern Depths art, one row per monster type
    ID3D11SamplerState* m_PointSampler = nullptr;

    // 3D models (asset/Monster/3D, kModelDef in Monsters.cpp) in place
    // of the sprites for the slimes, bats, goblin, brute and Chomp Bomb: one AnimationModel per
    // model with its idle, walk and attack clips (the two slimes share one, the two bats too),
    // posed and drawn once per monster. Draw collects them (and dying ones) while
    // it goes through the sprites, then draws them all together.
    AnimationModel* m_Model[kMonsterTypeCount] = {};    // null: the type stays a sprite
    std::vector<AnimationModel*> m_ModelOwned;          // each loaded file once
    bool  m_Use3D = true;                               // F1 > Monsters > 3D models
    // Toon look for the models, like the player's: characterPS (light bands, a minimum light) and a
    // dark inverted-hull outline (skinnedOutlineVS + flatColorPS, front faces culled). Each part is
    // skipped if its shader is missing.
    bool  m_ModelToon = true;
    bool  m_ModelOutline = true;
    float m_OutlineWidth = 0.007f;                      // world units (a tile is 1)
    ID3D11PixelShader*  m_ToonPS = nullptr;             // characterPS
    ID3D11PixelShader*  m_FlatPS = nullptr;             // flatColorPS
    ID3D11VertexShader* m_OutlineVS = nullptr;          // skinnedOutlineVS
    ID3D11Buffer*       m_CharBuffer = nullptr;         // b9 CharacterBuffer (character.hlsl)
    ID3D11RasterizerState* m_CullFront = nullptr;
    void UploadToonBuffer();
    float m_ModelSize[kMonsterTypeCount] = {};          // tiles (see kModelDef)
    float m_ModelLift[kMonsterTypeCount] = {};          // tiles above the feet height (DrawY)
    struct ModelDraw
    {
        AnimationModel* model;
        XMFLOAT4X4 world;
        XMFLOAT4   diffuse;                   // tint (fade, status colour, recolour)
        XMFLOAT3   emission;                  // hit flash, attack warning, status glow
        uint8_t    prev, clip;                // ModelClip: blending from prev to clip
        float      prevT, clipT, blend;       // seconds, and 0..1
    };
    std::vector<ModelDraw> m_ModelDraws;
    bool UseModel(MonsterType type) const;
    XMMATRIX ModelWorld(MonsterType type, float x, float y, float z, float yaw, float sx, float sy, float tilt,
                        const XMMATRIX& invView) const;
    ModelDraw MakeModelDraw(MonsterType type, const XMMATRIX& world, const XMFLOAT4& diffuse,
                            const XMFLOAT3& emission, uint8_t prev, float prevT, uint8_t clip, float clipT,
                            float blend) const;
    void UpdateModelAnim(Monster& m, float vx, float vz, float px, float pz, float dt);    // clip choice and facing
    void DrawModels(bool shadow);             // m_ModelDraws; shadow: depth only

    void PopulateFloor(const TileMap& map);
    void BuildFlow(const TileMap& map, int playerTile);
    void UpdateOne(Monster& m, const TileMap& map, float px, float pz, float dt);
    void Steer(const Monster& m, const TileMap& map, float px, float pz, float& sx, float& sz) const;
    void UpdateBrute(Monster& m, const TileMap& map, float px, float pz, float sx, float sz,
        float dt, float& vx, float& vz);
    // attack = true for the player's attacks and skills (crit already rolled): Executioner,
    // Venom Blade and the held weapon's element apply. false for direct damage (Thorns,
    // Aftershock, burn and poison ticks, shatters). elem: Elem::Count = the held weapon's element
    // for attacks, none otherwise; a direct hit can name one for its colour. chained = a shock
    // chain hit: the target's weakness applies, but it never chains again.
    bool Damage(Monster& m, float damage, float fromX, float fromZ, float knock, bool attack = true,
                Elem elem = Elem::Count, bool chained = false);
    void ApplyElement(Monster& m, Elem elem, float damage, float& knock);   // statuses + shock chain
    void OnDeathEffects(const Monster& m);                                  // burn spread, shatter
    void RemoveDead();
    int  FrameFor(const Monster& m) const;  // animation frame to draw (idle loop or attack pose)
    static bool Mirror(const Monster& m);   // draw the art mirrored (to face the way it goes)
    void ChompExplode(Monster& m);          // Chomp Bomb: blast where it stands, then it is gone
    void MonsterShot(const Monster& m);     // a shooter's orbs (kAttack: shots, spread, speed, range)
    void MonsterBurst(const Monster& m);    // the Sporecap's spore burst around itself
    void UpdateWitch(Monster& m, const TileMap& map, float px, float pz, float sx, float sz,
        float dt, float& vx, float& vz);    // the boss's moves (see the docs for the pattern)
    void WitchAction(Monster& m, uint8_t action, float px, float pz);   // start a move
    void WitchCue(Monster& m, float px, float pz);                       // its hit / cast moment
    void UpdateStars(float dt);
    void BuildAttackWarnings(const TileMap& map);       // red outlines where attacks will hit (m_WarnVerts)
    // Bind the texture and quad for a sprite frame (the witch: her own texture and quad)
    void BindSprite(MonsterType type, int frame, bool mirror, uint8_t witchClip, uint8_t witchDir);
    float DrawY(const Monster& m) const;    // feet height: flyers hover and bob, slimes hop
    int  Flow(int x, int z) const;
    MonsterType RandomType();
    void SpawnTutorialSlime(const TileMap& map, int k);    // one of the tutorial's slimes (spot k)
    float m_TutorialRespawn = 3.0f;                         // seconds until a missing tutorial slime returns

public:
    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
    void DrawShadow() override;     // sprite silhouettes (M8)

    void Spawn(MonsterType type, float x, float z);
    void SpawnTutorialSlimes(const TileMap& map);           // the tutorial (Play): three slimes east of the path

    // Melee swing: damages every monster in the arc. Returns how many were hit (killed or not).
    int HitInArc(float ox, float oz, float facing, float range, float arc, float damage);
    // Explosion / nova: every monster touching the circle; optional Frost Nova slow in seconds.
    // C7: elem picks the element (Elem::Count = the held weapon's), e.g. Toxic Cloud is always Venom.
    int HitInRadius(float x, float z, float radius, float damage, float knock, float slow = 0.0f, bool attack = true,
                    Elem elem = Elem::Count);
    // C7 weapon skills: stun or freeze every monster touching the circle for some seconds
    void StunInRadius(float x, float z, float radius, float seconds, bool shock = false);   // shock: crackles while stunned
    void FreezeInRadius(float x, float z, float radius, float seconds);
    // C7 Blizzard Step: freeze monsters within (their radius + extra), each once per hitId
    void FreezeOnce(float x, float z, float extra, int hitId, float seconds);
    // Bolt: the first monster within (its radius + extra) of the point. True if one was hit.
    bool HitAtPoint(float x, float z, float extra, float damage, float fromX, float fromZ);
    // Piercing bolt (C5): up to maxHits monsters within (their radius + extra) not yet hit by
    // hitId. Returns how many were hit.
    int HitPierce(float x, float z, float extra, float damage, int hitId, float fromX, float fromZ, int maxHits);
    // Dash / slash wave: monsters within (their radius + extra), each hit once per hitId.
    int HitOnce(float x, float z, float extra, float damage, int hitId, float knock);
    int HitAlongDash(float x, float z, float damage, int dashId) { return HitOnce(x, z, 0.8f, damage, dashId, 4.0f); }
    int NewHitId() { return ++m_NextHitId; }
    // Nearest visible monster within reach; writes its direction to angle.
    bool FindTarget(float x, float z, float reach, float& angle) const;

    void KillAll();
    const Monster* GetBoss() const;     // the witch while she is alive and awake (the HUD's boss bar)
    const std::vector<Monster>& GetList() const { return m_List; }
    // Where the monster with this uid is drawn over the coming update (the middle of its
    // blended step; for ImGui drawing, which is built once per update); false if gone
    bool DrawPos(uint32_t uid, float& x, float& z) const;
    // C6 debug (F1): give every monster a status: Fire burns, Frost freezes, Venom poisons
    void ApplyStatusAll(Elem elem);
    int Count() const { return (int)m_List.size(); }
    int AwakeCount() const;
    bool& Frozen() { return m_Frozen; }
    // F1 > Monsters: the 3D models
    bool& Use3D() { return m_Use3D; }
    bool& ModelToon() { return m_ModelToon; }
    bool& ModelOutline() { return m_ModelOutline; }
    float& OutlineWidth() { return m_OutlineWidth; }
    float& ModelSize(MonsterType t) { return m_ModelSize[(int)t]; }
    float& ModelLift(MonsterType t) { return m_ModelLift[(int)t]; }
    bool HasModel(MonsterType t) const { return m_Model[(int)t] != nullptr; }
    static void LoadAssets();       // loading screen thread: import the monster models ahead of time
};

