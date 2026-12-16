#pragma once
// Projectiles: things the player's attacks and skills put into the world -
// bolts from bolt weapons (C5: speed, pierce, burst and colour come from the weapon),
// Miner dynamite, and the expanding rings that show explosions, Frost Nova and Whirlwind.
// Plain structs in vectors, removed with swap-and-pop.

#include "GameObject.h"
#include "renderer.h"
#include <vector>
#include <cstdint>
#include "Blend.h"

struct Bolt
{
    float x, z, vx, vz;
    float life;         // seconds left
    float damage, mine;
    int   hitsLeft;     // monsters it can still hit (1 + pierce)
    int   hitId;        // piercing bolts hit each monster once
    float burst;        // > 0: soft explosion of this radius where it stops (70% damage)
    float r, g, b;      // tint (the weapon's element colour)
    bool  fire;         // a fire bolt: flames trail behind it and burst where it lands (VFX)
    bool  venom;        // a venom bolt: drips behind it and splashes where it lands (VFX)
    bool  earth;        // an earth bolt: dust behind it, rocks burst up where it lands (VFX)
    bool  frost;        // a frost bolt: icy mist and snow behind it, frost bursts where it lands (VFX)
    bool  shock;        // a shock bolt: crackles in flight, arcs and sparks where it lands (VFX)
    bool  arrow;        // shot from a bow: drawn as an arrow along its flight instead of the round bolt
    bool  knife;        // a thrown knife (Fan of Knives): drawn as a spinning knife
    bool  javelin;      // a thrown spear (Javelin): the arrow drawn long, with the arrow's trail and hits
    bool  arcane;       // the Mage's Staff bolt (no element, violet): an arcane orb trail (VFX)
    bool  hostile;      // a monster's shot (the witch's gold orb): hurts the player, not monsters
    const char* source; // hostile: the monster's name, for "Slain by the ..."
    BlendPos blend;     // smooth drawing between updates
};

struct Wave             // Sword Wave: pierces monsters, stops at walls and blocks
{
    float x, z, vx, vz;
    float life;
    float damage, mine;
    int   hitId;
    BlendPos blend;
};

struct Bomb
{
    float startX, startZ, targetX, targetZ;
    float x, z, y;
    float t, duration;
    float radius, damage, mine;
    bool  visible;      // false: a delayed explosion (Chain Blast), nothing is drawn
    BlendPos blend;
};

struct StuckArrow       // an arrow left in the floor or a wall for a moment (drawn only)
{
    float x, z, angle;
    float t, life;
    bool  wall;         // in a wall: level; in the floor: head down at a slant
    float len, wid;     // drawn size (a javelin is bigger)
};

struct Ring
{
    float x, z, radius;
    float t, life;
    float r, g, b;
};

class Projectiles : public GameObject
{
private:
    std::vector<Bolt> m_Bolts;
    std::vector<Wave> m_Waves;
    std::vector<Bomb> m_Bombs;
    std::vector<Ring> m_Rings;
    std::vector<StuckArrow> m_Stuck;
    float m_Time = 0.0f;

    ID3D11Buffer* m_BoltVB = nullptr;
    ID3D11Buffer* m_BombVB = nullptr;
    ID3D11Buffer* m_RingVB = nullptr;           // flat quad on the floor, centred
    ID3D11ShaderResourceView* m_Atlas = nullptr;
    ID3D11ShaderResourceView* m_RingTexture = nullptr;
    ID3D11ShaderResourceView* m_ArrowTexture = nullptr;     // made in Init: head, shaft and fletching, pointing +x
    ID3D11ShaderResourceView* m_KnifeTexture = nullptr;     // made in Init: blade and handle, pointing +x
    ID3D11SamplerState* m_PointSampler = nullptr;
    ID3D11InputLayout* m_VertexLayout = nullptr;
    ID3D11VertexShader* m_VertexShader = nullptr;
    ID3D11PixelShader* m_PixelShader = nullptr;

    void Explode(float x, float z, float radius, float damage, float mine);
    void EndBolt(const Bolt& b);    // burst, if the bolt has one
public:
    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;

    // Bolt (C5): flies at speed tiles/s for 12 / speed seconds (about 12 tiles), mines the first
    // block, hits 1 + pierce monsters; burst > 0 makes a soft explosion where it stops.
    // C7: life > 0 overrides the flight time; pierce < 0 = pierces every monster (Javelin).
    void FireBolt(float x, float z, float angle, float damage, float mine,
                  float speed, int pierce, float burst, uint32_t rgb, float life = 0.0f, bool arrow = false,
                  bool knife = false, bool javelin = false);
    // A monster's shot (the Gloamleaf Witch's Gilded orb): a big round magic ball with a glowing
    // trail in rgb, flies straight for range tiles, stops at walls and ore (without mining),
    // hurts only the player.
    void FireHostileOrb(float x, float z, float angle, int damage, float speed, float range, uint32_t rgb,
                        const char* source = nullptr);     // source: the monster's name (null: the witch)
    // Drop everything in flight (bolts, waves, bombs and queued blasts, rings, stuck arrows): the
    // stairs call it so nothing carries over onto the next floor's map.
    void Clear();
    // Soft explosion (C5: bolt bursts, Thunder Hammer shockwave): hurts monsters, no mining,
    // small flash and shake, few debris.
    // C7: mine > 0 also mines the blocks in the radius (Earthsplitter).
    void SoftBlast(float x, float z, float radius, float damage, uint32_t rgb, float mine = 0.0f);
    // Miner dynamite: lands on the target after 0.65 s (stops short at walls) and explodes.
    void ThrowBomb(float x, float z, float targetX, float targetZ, float radius, float damage, float mine);
    // Visual only: a ring that grows to radius and fades out.
    void AddRing(float x, float z, float radius, uint32_t rgb, float life = 0.4f);
    // Warrior Sword Wave: 9 tiles/s for 0.5 s, pierces every monster once.
    void FireWave(float x, float z, float angle, float damage, float mine);
    // Chain Blast: an explosion at (x, z) after delay seconds.
    void QueueExplosion(float x, float z, float delay, float radius, float damage, float mine);

    int Count() const { return (int)(m_Bolts.size() + m_Waves.size() + m_Bombs.size()); }
};

