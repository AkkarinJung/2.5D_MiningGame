#pragma once
// CharacterData: the 3D character template (P4). One table row per class says which model it
// uses, which clips it plays and where held weapons sit, so adding a class (or giving a class
// its own model) means editing this file, not Player.cpp.
//
// Every class shares the same Mixamo skeleton (mixamorig:Hips, mixamorig:RightHand...), so
// any clip plays on any class. Every class has its own model and clips.
//
// Held weapons are the OBJ meshes in asset\model\<Class>\<Weapon>. Each is drawn on the hand
// bone (AnimationModel::GetBoneMatrix) with the grip below. The numbers were measured from the
// rig and the meshes (the grip runs diagonally across the fist, the head of a pick or the edge
// of a blade leads the swing); fine-tune them live in F1 > Character.

#include "ClassData.h"
#include "WeaponData.h"
#include <DirectXMath.h>

// The standard clip set. Every class lists its files in this order.
enum Clip { ClipIdle, ClipRun, ClipAttack1, ClipAttack2, ClipAttack3, ClipMine, ClipThrow, ClipHurt, ClipDrink,
            ClipShoot, ClipSkill, ClipLunge, ClipCount };
// ClipShoot: firing a bow (Spark Bow, Venom Bow; the Mage and the Rogue), the arrow leaves at the
// clip's hit (the string's release) and the bow sits in the left hand meanwhile (Player::WeaponMatrix).
// ClipSkill: the class skill's move (the Warrior's Whirlwind spin; Crystal Storm too). ClipLunge: the
// Warrior's Lunge (the sword's weapon skill). A class without one lists its throw clip there
// (already loaded, never played). Sword_Lunge.fbx (1.2 s): a small wind-up to 0.23 s, the thrust
// from 0.27 s, fastest at 0.40 s, done by 0.53 s, then recovery; played from 0.20 s to 0.80 s.
// The other class and weapon skills reuse the clips above (WeaponSkills::SkillClip, Player::UseSkill).
// Bow_Shot.fbx (1.8 s): both hands raise the bow by 0.9 s, the string is let go at 1.15 s (the
// right hand's jerk), the arms come down from 1.3 s; played from 0.45 s (the bow half raised) to
// 1.40 s. GreatSword_Spin360.fbx (1.5 s): wind-up to 0.43 s, the spin fastest at 0.67 s, still
// from 1.35 s; played from 0.40 s to 1.10 s.

// One clip. Times are seconds into the clip file. One-shot clips play only start..end (the
// Mixamo files stand idle for a while before the real wind-up), and hit is the moment the
// swing lands: damage, bolts and mining happen there. Hit times were measured from the
// clips themselves: the frame where the right hand moves fastest (the impact).
struct ClipFile
{
    const char* file;
    const char* name;
    bool  loop;
    float start, hit, end;      // one-shot clips only
    float blendIn;              // seconds to fade into this clip
    bool  thrust = false;       // attack clips: a stab (narrow, longer hit area) instead of a slash
    float time = 1.0f;          // attack clips: the swing (and its cooldown) lasts this x the weapon's pace
    float hipsTurn = 0.0f;      // degrees about X on the clip's hips: a clip from an upright rig on a model
                                // exported lying down (the Rogue's bow shot on the Mage: 90, undoing her
                                // rootPitch -90 as her own clips do). AnimationModel::SetClipHipsTurn
};

static const ClipFile kMinerClips[ClipCount] =
{
    //  file                                                                 name       loop   start  hit    end    blend
    { "asset\\model\\Miner\\Neutral_Idle.fbx",                              "Idle",    true,  0.0f,  0.0f,  0.0f,  0.15f },
    { "asset\\model\\Miner\\Standing_Walk_Forward.fbx",                     "Run",     true,  0.0f,  0.0f,  0.0f,  0.12f },
    { "asset\\model\\Miner\\Standing_Melee_Attack_Downward_Attack1.fbx",    "Attack1", false, 0.40f, 0.83f, 1.15f, 0.05f },
    { "asset\\model\\Miner\\Stable_Sword_Outward_Slash_Attack2.fbx",        "Attack2", false, 0.35f, 0.78f, 1.15f, 0.05f },
    { "asset\\model\\Miner\\Stable_Sword_Inward_Slash_Attack3.fbx",         "Attack3", false, 0.75f, 1.17f, 1.50f, 0.05f },
    { "asset\\model\\Miner\\Heavy_Weapon_Swing_Mining.fbx",                 "Mine",    false, 1.75f, 2.47f, 2.85f, 0.05f },
    { "asset\\model\\Miner\\Throw.fbx",                                     "Throw",   false, 0.35f, 0.88f, 1.30f, 0.05f },
    { "asset\\model\\Miner\\Standing_React_Small_From_Headshot_HurtReaction.fbx", "Hurt", false, 0.0f, 0.10f, 0.97f, 0.03f },
    { "asset\\model\\Miner\\Drinking.fbx",                                  "Drink",   false, 1.80f, 2.90f, 3.60f, 0.10f },
    { "asset\\model\\Miner\\Throw.fbx", "Shoot",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (no bows)
    { "asset\\model\\Miner\\Throw.fbx", "Skill",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (Dynamite plays the throw)
    { "asset\\model\\Miner\\Throw.fbx", "Lunge",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (no Lunge)
};

// The Warrior (chibi knight, Great Sword set). Great_Sword_Idle.fbx carries the skinned model and
// its 50 embedded textures as well as the idle. There is no Warrior mining or throw clip yet, so
// those two borrow the Miner's (same skeleton). Hit times are where the posed sword tip (the
// engine's import + the held sword) is furthest out in front: Attack1's low sweep at 0.90 s, the
// thrust driving forward from overhead at 0.88 s, Attack3's slash at 0.65 s. Each window starts with
// the sword cocked and ends back in guard, so a spammed combo never shows one move's strike inside
// the next (the old 0.50 s hits cut Attack2 off right before its thrust). Fine-tune in F1 > Character.
static const ClipFile kWarriorClips[ClipCount] =
{
    //  file                                                                   name       loop   start  hit    end    blend
    { "asset\\model\\Warrior\\Great_Sword_Idle.fbx",                          "Idle",    true,  0.0f,  0.0f,  0.0f,  0.15f },
    { "asset\\model\\Warrior\\Great_Sword_Walk_Idle.fbx",                     "Run",     true,  0.0f,  0.0f,  0.0f,  0.12f },
    { "asset\\model\\Warrior\\Great_Sword_Slash_Attack1.fbx",                 "Attack1", false, 0.55f, 0.90f, 1.20f, 0.05f },
    { "asset\\model\\Warrior\\Great_Sword_Attack_Attack2.fbx",                "Attack2", false, 0.35f, 0.88f, 1.15f, 0.05f, true, 1.5f },  // thrust: plays 1.5x as long
    { "asset\\model\\Warrior\\Great Sword Slash_Attack3.fbx",                 "Attack3", false, 0.15f, 0.65f, 0.95f, 0.05f },
    { "asset\\model\\Miner\\Heavy_Weapon_Swing_Mining.fbx",                   "Mine",    false, 1.75f, 2.47f, 2.85f, 0.05f },
    { "asset\\model\\Miner\\Throw.fbx",                                       "Throw",   false, 0.35f, 0.88f, 1.30f, 0.05f },
    { "asset\\model\\Warrior\\Standing_React_Small_From_Headshot_HurtReaction.fbx", "Hurt", false, 0.0f, 0.10f, 0.97f, 0.03f },
    { "asset\\model\\Warrior\\Drinking.fbx",                                  "Drink",   false, 1.80f, 2.90f, 3.60f, 0.10f },
    { "asset\\model\\Miner\\Throw.fbx", "Shoot",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (no bows)
    { "asset\\model\\Warrior\\GreatSword_Spin360.fbx",                       "Skill",   false, 0.40f, 0.67f, 1.10f, 0.05f },  // Whirlwind
    { "asset\\model\\Warrior\\Sword_Lunge.fbx",                              "Lunge",   false, 0.20f, 0.40f, 0.80f, 0.05f },  // Lunge (weapon skill)
};

// The Mage (witch girl, Tripo model rigged in Mixamo). Idle.fbx carries the skinned model and its
// embedded textures as well as the idle. Her combo is only two swings, each casting her bolt at
// its hit, and both are slow (time 1.5: a swing and its cooldown last 1.5x the staff's pace). She
// has no mining swing (her normal attack mines) and no throw (a bomb leaves her hand without a
// clip): see CharacterDef::comboSwings, mineClip, throwClip. The Attack3, Mine and Throw rows below
// are never played; they point at her own files so nothing extra loads.
// Her two slashes are the same Mixamo moves as the Miner's but cut differently (the inward slash
// is 2.20 s, not 2.03 s), so their hit times were measured again from her files: the frame where
// the whole body moves fastest (the outward slash peaks at 0.80 s, the inward slash at 1.10 s),
// with the hit set at or just before that peak. Fine-tune in F1 > Character.
static const ClipFile kMageClips[ClipCount] =
{
    //  file                                                                 name       loop   start  hit    end    blend
    { "asset\\model\\Mage\\Idle.fbx",                                        "Idle",    true,  0.0f,  0.0f,  0.0f,  0.15f },
    { "asset\\model\\Mage\\Iv_Pole_Walking.fbx",                             "Run",     true,  0.0f,  0.0f,  0.0f,  0.12f },
    { "asset\\model\\Mage\\Stable_Sword_Outward_Slash_Attack1.fbx",          "Attack1", false, 0.40f, 0.75f, 1.20f, 0.05f, false, 1.5f },
    { "asset\\model\\Mage\\Stable_Sword_Inward_Slash_Attack2.fbx",           "Attack2", false, 0.65f, 1.10f, 1.40f, 0.05f, false, 1.5f },
    { "asset\\model\\Mage\\Stable_Sword_Inward_Slash_Attack2.fbx",           "Attack3", false, 0.65f, 1.10f, 1.40f, 0.05f, false, 1.5f },  // unused (2-swing combo)
    { "asset\\model\\Mage\\Stable_Sword_Outward_Slash_Attack1.fbx",          "Mine",    false, 0.40f, 0.75f, 1.20f, 0.05f },                // unused (mineClip false)
    { "asset\\model\\Mage\\Stable_Sword_Outward_Slash_Attack1.fbx",          "Throw",   false, 0.40f, 0.75f, 1.20f, 0.05f },                // unused (throwClip false)
    { "asset\\model\\Mage\\Standing_React_Small_From_Headshot_HurtReaction.fbx", "Hurt", false, 0.0f, 0.10f, 0.97f, 0.03f },
    { "asset\\model\\Mage\\Drinking.fbx",                                    "Drink",   false, 1.80f, 2.90f, 3.60f, 0.10f },
    { "asset\\model\\Rogue\\Bow_Shot.fbx",                                  "Shoot",   false, 0.45f, 1.15f, 1.40f, 0.05f, false, 1.0f, 90.0f },  // Rogue rig: stand it up
    { "asset\\model\\Mage\\Stable_Sword_Outward_Slash_Attack1.fbx", "Skill",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (Frost Nova plays no clip)
    { "asset\\model\\Mage\\Stable_Sword_Outward_Slash_Attack1.fbx", "Lunge",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (no Lunge)
};

// The Rogue (Mixamo rig, like the Miner: no lying-down fix needed). T-Pose.fbx carries the skinned
// model and its embedded texture; the idle is Knife_Idle. Two sword-and-shield slashes and an outward
// slash make her combo. She has no mining swing (her normal attack mines, as the Mage's does). Her
// throw, hurt and drink are the same Mixamo files as the Miner's, so they keep his times. The slash
// hits were measured from her files: the frame where the whole body moves fastest (Attack1 peaks at
// 0.57-0.70 s, Attack2 at 0.93-1.00 s, Attack3 at 0.83-0.93 s), with the hit at or just before it.
// The Mine row is never played; it points at her own file so nothing extra loads.
// Fine-tune in F1 > Character.
static const ClipFile kRogueClips[ClipCount] =
{
    //  file                                                                 name       loop   start  hit    end    blend
    { "asset\\model\\Rogue\\Knife_Idle.fbx",                                "Idle",    true,  0.0f,  0.0f,  0.0f,  0.15f },
    { "asset\\model\\Rogue\\Standing_Walk_Forward.fbx",                     "Run",     true,  0.0f,  0.0f,  0.0f,  0.12f },
    { "asset\\model\\Rogue\\Sword_And_Shield_Slash_Attack1.fbx",            "Attack1", false, 0.20f, 0.57f, 0.95f, 0.05f },
    { "asset\\model\\Rogue\\Sword_And_Shield_Slash_Attack2.fbx",            "Attack2", false, 0.50f, 0.92f, 1.30f, 0.05f },
    { "asset\\model\\Rogue\\Stable_Sword_Outward_Slash_Attack3.fbx",        "Attack3", false, 0.40f, 0.82f, 1.20f, 0.05f },
    { "asset\\model\\Rogue\\Sword_And_Shield_Slash_Attack1.fbx",            "Mine",    false, 0.20f, 0.57f, 0.95f, 0.05f },   // unused (mineClip false)
    { "asset\\model\\Rogue\\Throw.fbx",                                     "Throw",   false, 0.35f, 0.88f, 1.30f, 0.05f },
    { "asset\\model\\Rogue\\Standing_React_Small_From_Headshot_HurtReaction.fbx", "Hurt", false, 0.0f, 0.10f, 0.97f, 0.03f },
    { "asset\\model\\Rogue\\Drinking.fbx",                                  "Drink",   false, 1.80f, 2.90f, 3.60f, 0.10f },
    { "asset\\model\\Rogue\\Bow_Shot.fbx",                                  "Shoot",   false, 0.45f, 1.15f, 1.40f, 0.05f },
    { "asset\\model\\Rogue\\Throw.fbx", "Skill",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (Shadow Dash plays no clip)
    { "asset\\model\\Rogue\\Throw.fbx", "Lunge",   false, 0.35f, 0.88f, 1.30f, 0.05f },   // unused (no Lunge)
};

// ---- Held weapon meshes ----
enum class WeaponMesh : uint8_t { None, Pickaxe, Sword, Dagger, Staff, Bow, Hammer, Axe, Spear, Count };

struct WeaponMeshDef
{
    const char* file;           // OBJ, 1 unit tall, handle at the bottom
    float grip[3];              // the point held in the fist, in the mesh's own units
    float length;               // drawn this long (world units; the player is 1 tall)
    float right[3];             // rotation in the right hand: pitch, yaw, roll in degrees
    float left[3];              // and in the left hand (dual daggers)
};

// Mutable so F1 > Character can tune it live (copy the numbers back here when happy). A
// function-local static in an inline function is one table for the whole program (a plain
// static array in a header would be a separate copy in every .cpp).
inline WeaponMeshDef* WeaponMeshTable()
{
    static WeaponMeshDef table[(int)WeaponMesh::Count] =
    {
        { nullptr, {}, 0.0f, {}, {} },
        { "asset\\model\\Miner\\Pickaxe\\pickaxe.obj",       { -0.195f, 0.14f, 0.359f }, 0.42f, { 30.2f, -141.9f, 57.7f }, { 32.3f, 38.6f, 57.4f } },
        { "asset\\model\\Warrior\\Sword\\Sword\\sword.obj",  {  0.0f,   0.13f, 0.0f   }, 0.55f, { -0.2f,  179.3f, 35.4f }, {  1.2f, -0.1f, 33.9f } },
        { "asset\\model\\Rogue\\Dagger\\Dagger\\dagger.obj", {  0.0f,   0.10f, 0.0f   }, 0.30f, { -0.4f,  179.2f, 35.8f }, {  1.1f, -0.2f, 34.3f } },
        { "asset\\model\\Mage\\Staff\\Staff\\staff.obj",     { -0.032f, 0.45f, 0.0f   }, 0.80f, { -0.4f,  179.3f, 79.1f }, {  1.1f, -0.1f, 77.6f } },
        // made in code (asset/model/Bow): tips at y 0 and 1, the grip in the middle of the belly. Held
        // upright at the side (the staff's turn minus a quarter turn of roll), never in reverse grip
        { "asset\\model\\Bow\\bow.obj",                     {  0.0f,   0.50f, 0.13f  }, 0.75f, { -0.4f,  179.3f, -10.9f }, { -107.5f, 181.2f, 102.4f } },   // left: the bow shot (upright, belly to the aim)
        // made in code (asset/model/Hammer): 1 tall like the sword, handle at the bottom, head along x
        { "asset\\model\\Hammer\\hammer.obj",               {  0.0f,   0.14f, 0.0f   }, 0.62f, { -0.2f,  179.3f, 35.4f }, {  1.2f, -0.1f, 33.9f } },
        // made in code (asset/model/Axe): 1 tall like the sword, handle at the bottom, blade toward +x
        { "asset\\model\\Axe\\axe.obj",                     {  0.0f,   0.14f, 0.0f   }, 0.62f, { -0.2f,  179.3f, 35.4f }, {  1.2f, -0.1f, 33.9f } },
        // made in code (asset/model/Spear): 1 tall, butt at the bottom, held like the staff (Pole weapons used the staff)
        { "asset\\model\\Spear\\spear.obj",                 {  0.0f,   0.37f, 0.0f   }, 0.95f, { -0.4f,  179.3f, 79.1f }, {  1.1f, -0.1f, 77.6f } },
    };
    return table;
}

// Which mesh a weapon shows, and whether the left hand holds a second one
inline WeaponMesh WeaponMeshFor(WeaponId id, bool* dual = nullptr)
{
    const WeaponDef& w = kWeapon[(int)id];
    if (dual)
        *dual = (w.fam == WFam::Knife) || id == WeaponId::RogueDaggers;
    switch (w.fam)
    {
    case WFam::Class:
        switch (id)
        {
        case WeaponId::WarriorSword: return WeaponMesh::Sword;
        case WeaponId::MinerPickaxe: return WeaponMesh::Pickaxe;
        case WeaponId::MageStaff:    return WeaponMesh::Staff;
        default:                     return WeaponMesh::Dagger;
        }
    case WFam::Blade: return WeaponMesh::Sword;
    case WFam::Heavy: return id == WeaponId::ThunderHammer ? WeaponMesh::Hammer : WeaponMesh::Axe;     // Quarry Axe: the axe
    case WFam::Pole:  return id == WeaponId::RockbreakerMaul ? WeaponMesh::Hammer : WeaponMesh::Spear;  // the maul is a hammer
    case WFam::Magic: return WeaponMesh::Staff;
    case WFam::Knife: return WeaponMesh::Dagger;
    case WFam::Shot:  return WeaponMesh::Bow;        // Spark Bow, Venom Bow
    default:          return WeaponMesh::None;
    }
}

// ---- Characters ----
struct CharacterDef
{
    const char* model;          // skinned FBX (Mixamo skeleton)
    float height;               // world units (the model scales itself to this)
    const ClipFile* clips;      // ClipCount entries in Clip order
    float runClipSpeed;         // tiles per second the run clip's feet move at 1x (foot sliding)
    const char* rightHand;      // bone the weapon is held in
    const char* leftHand;       // bone of the off-hand (dual daggers)
    float rightGrip[3];         // grip point in the hand bone's space (world units)
    float leftGrip[3];
    uint32_t color;             // P5: class colour (rim light, silhouette behind walls), 0xRRGGBB
    bool hair = false;          // the hair hanging below the head swings (AnimationModel::SetHair;
                                // F1 > Character > Hair). The Miner's long lock; the Warrior wears a helmet.
    int  comboSwings = 3;       // swings in the attack combo (2 or 3); the last one is the finisher
    bool mineClip = true;       // false: no mining swing, breaking blocks plays the normal combo swing
    bool throwClip = true;      // false: no throw clip. Bolt weapons cast on the combo swings, and a
                                // bomb leaves the hand without an animation
    float rootPitch = 0.0f;     // degrees: turns the whole skeleton about X, for a rig exported lying
                                // down (the Tripo-rigged Mage). F1 > Character > Stand up (deg)
    float hairSwing = 1.0f;     // how much this character's hair swings (1 = full). F1 > Character > Hair
    float walkWeaponRot[3] = { 0.0f, 0.0f, 0.0f };  // extra turn of the right-hand weapon while the walk
                                // clip plays (pitch, yaw, roll degrees, in the hand). The Mage's pole walk
                                // holds the fist upright, which stood the weapon straight up.
                                // F1 > Character > Walk rot
    float walkUpright = 0.0f;   // while walking, stand the right-hand weapon this much toward straight up
                                // in the world (0 = as the hand holds it, 1 = exactly vertical). The Mage's
                                // staff, like a walking pole. F1 > Character > Walk upright
    bool dualWield = true;      // knives and daggers show one in each hand; false: only the right hand
    bool reverseGrip = false;   // the blade points down out of the bottom of the fist (the Rogue's
                                // dagger). F1 > Character > Reverse grip
    float idleWeaponRot[3] = { 0.0f, 0.0f, 0.0f };  // extra turn of the right-hand weapon while the idle
                                // clip plays (pitch, yaw, roll degrees, in the hand, about the grip).
                                // The weapon numbers above fit the attack clips' fist; the idle clips
                                // hold the hand differently, which left the weapon at odd angles when
                                // standing still. F1 > Character > Idle rot
    bool idleRotInAttack = false;   // keep the idle turn on all the time, attacks too: the weapon keeps
                                // its standing angle in the hand and only follows the hand (the Rogue's
                                // reverse-grip knife). F1 > Character > Idle rot in attacks
};

// Index with PlayerClass (Warrior, Miner, Mage, Rogue). Mutable for F1 tuning (one table, as above).
inline CharacterDef* CharacterTable()
{
    static CharacterDef table[(int)PlayerClass::Count] =
    {
        // Warrior (its own chibi knight model; grip starts from the Miner's, tune in F1 > Character)
        { "asset\\model\\Warrior\\Great_Sword_Idle.fbx", 1.0f, kWarriorClips, 0.95f, "mixamorig:RightHand", "mixamorig:LeftHand",
          { -0.0147f, 0.060f, -0.029f }, { 0.0153f, 0.0547f, -0.0256f }, 0xff7a52, false, 3, true, true, 0.0f, 1.0f, { 0.0f, 0.0f, 0.0f }, 0.0f, true, false,
          { 1.5f, 1.1f, -48.8f } },    // idle: the sword stands up at the ready
        // Miner
        { "asset\\model\\Miner\\Neutral_Idle.fbx", 1.0f, kMinerClips, 0.85f, "mixamorig:RightHand", "mixamorig:LeftHand",
          { -0.0147f, 0.060f, -0.029f }, { 0.0153f, 0.0547f, -0.0256f }, 0xffc35a, true, 3, true, true, 0.0f, 1.0f, { 0.0f, 0.0f, 0.0f }, 0.0f, true, false,
          { -7.9f, -1.1f, -69.4f } },  // idle: the pickaxe is held head up, not hanging upside down
        // Mage (witch girl; her walk is a slower stride than the Miner's: 1.57 s a cycle, not 1.32 s.
        // Grip starts from the Miner's, tune in F1 > Character)
        { "asset\\model\\Mage\\Idle.fbx", 1.0f, kMageClips, 0.72f, "mixamorig:RightHand", "mixamorig:LeftHand",
          { -0.0147f, 0.060f, -0.029f }, { 0.0153f, 0.0547f, -0.0256f }, 0x7aa8ff, true, 2, false, false, -90.0f, 0.45f, { 0.0f, 0.0f, 0.0f }, 1.0f, true, false,
          { 1.1f, 8.6f, -41.9f } },    // 2-swing combo, no mine or throw clip; Tripo rig lies down; calmer hair; the pole walk holds the weapon upright; idle: the staff runs up through the fist, head up
        // Rogue (her walk is a quicker stride than the Miner's: 1.18 s a cycle, not 1.32 s.
        // Grip starts from the Miner's, tune in F1 > Character)
        { "asset\\model\\Rogue\\T-Pose.fbx", 1.0f, kRogueClips, 0.95f, "mixamorig:RightHand", "mixamorig:LeftHand",
          { 0.013f, 0.069f, 0.020f }, { 0.0153f, 0.0547f, -0.0256f }, 0x8ee070, true, 3, false, true, 0.0f, 1.0f, { 0.0f, 0.0f, 0.0f }, 0.0f, false, true, { 1.8f, -85.0f, -40.0f }, true },   // no mining clip; one knife, reverse grip, held at the idle angle in attacks too
    };
    return table;
}

// The extra turn of the right-hand weapon while the idle clip shows: idle = how much of the
// pose is the idle clip (0..1, follows the crossfade). Goes right after the weapon's own
// rotation in the weapon matrix (Player, TitleStage, ClassShowcase). Identity when unused.
inline DirectX::XMMATRIX IdleWeaponTurn(const CharacterDef& ch, float idle)
{
    using namespace DirectX;
    const float* r = ch.idleWeaponRot;
    if (ch.idleRotInAttack)
        idle = 1.0f;                // the standing angle all the time, not only while idle
    if (idle <= 0.0f || (r[0] == 0.0f && r[1] == 0.0f && r[2] == 0.0f))
        return XMMatrixIdentity();
    const XMVECTOR q = XMQuaternionRotationRollPitchYaw(XMConvertToRadians(r[0]), XMConvertToRadians(r[1]), XMConvertToRadians(r[2]));
    return XMMatrixRotationQuaternion(XMQuaternionSlerp(XMQuaternionIdentity(), q, idle < 1.0f ? idle : 1.0f));
}

// Template switches (F1 > Character)
struct CharacterSettings
{
    bool  weapons = true;       // draw held weapons
    bool  legLayer = true;      // legs keep running under attacks while moving
    bool  smoothTurn = true;    // turn toward the move direction instead of snapping
    float turnSpeed = 20.0f;    // radians per second
    // P5 character shading
    bool  toon = true;          // light in hard bands (cel shading) instead of a smooth gradient
    float toonBands = 3.0f;
    float toonSoftness = 0.06f; // width of the soft edge between bands (0..0.5)
    bool  rim = false;          // class-coloured rim light on the model's edges (glow)
    float rimStrength = 0.55f;
    float rimPower = 3.0f;      // higher = thinner rim
    float minLight = 0.16f;     // the model never gets darker than this (outside the lamp)
    bool  outline = true;       // dark inverted-hull outline
    float outlineWidth = 0.006f;    // world units (the player is 1 tall)
    bool  weaponToon = true;    // the held weapon gets the same toon bands as the body
    bool  weaponOutline = true; // and the same dark outline
    bool  silhouette = true;    // show the player where walls hide it
    int   silhouetteStyle = 0;  // 0 = dither (the real character through pixel holes), 1 = flat class colour
    float silhouetteAlpha = 0.45f;  // flat style only
};
inline CharacterSettings& GetCharacterSettings() { static CharacterSettings s; return s; }
