// WeaponSkills.cpp
// One case per weapon skill (numbers from the Crafting Update weapon-skill table), the shared
// cooldown, the delayed-event queue, and the skill button (ImGui, bottom centre, with a
// cooldown fill). Damage is the player's attack x the skill's percentage, one crit roll per cast.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "Player.h"
#include "CharacterData.h"
#include "Monsters.h"
#include "Projectiles.h"
#include "TileMap.h"
#include "GameState.h"
#include "Juice.h"
#include "VFX.h"
#include "Lighting.h"
#include "DebugUI.h"
#include "Text.h"
#include "Elements.h"
#include "WeaponSkills.h"
#include "OptionsMenu.h"
#include "MouseAim.h"
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <string>

#include "imgui/imgui.h"

namespace
{
    WeaponSkills::Settings g_Settings;

    uint32_t ElemColor(Elem e, uint32_t none)
    {
        return e == Elem::None ? none : kElem[(int)e].color;
    }

    // Skills cast at a spot on the floor: the farthest the cursor can put it (reach), how far
    // keyboard auto-aim puts it, and the size of the area (for the preview)
    struct TargetDef { float reach, autoDistance, radius; };
    bool Targeted(WeaponId id, TargetDef& t)
    {
        switch (id)
        {
        case WeaponId::FireStaff:    t = { 6.0f, 4.0f, 2.0f }; return true;    // Meteor
        case WeaponId::VenomBow: t = { 5.0f, 3.0f, 1.7f }; return true;    // Toxic Cloud
        case WeaponId::MageStaff:    t = { 3.2f, 3.2f, 0.3f }; return true;    // Blink (radius: the player's size)
        default: return false;
        }
    }

    bool SkillKeyHeld() { return Input::GetKeyPress('Z') || Input::GetKeyPress(VK_MBUTTON); }
}

WeaponSkills::Settings& WeaponSkills::GetSettings() { return g_Settings; }

void WeaponSkills::Init()
{
    m_Layer = 4;
    m_Timer = 0.0f;
    m_Events.clear();
    m_Events.reserve(64);
}

void WeaponSkills::Uninit()
{
    m_Events.clear();
    GameObject::Uninit();
}

float WeaponSkills::GetCooldown(const Player& player) const
{
    return kWeaponSkill[(int)player.GetWeapon()].cooldown * player.GetCooldownScale();
}

void WeaponSkills::Update()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    if (!player || !map)
        return;

    // A new floor drops whatever was still queued (it belonged to the old map)
    if (map->GetSeed() != m_Seed)
    {
        m_Seed = map->GetSeed();
        m_Events.clear();
    }

    // The button stays up through hit-stop (it used to vanish for those frames)
    bool clicked = false;
    if (!MenuOpen() && !player->IsDead())
        DrawButton(*player, clicked);

    // Read the press before the pause check: during a hit-stop freeze (every hit, kill and
    // hurt) this update stops early, and a Z press made then used to be lost. It is kept for a
    // moment and used as soon as the freeze ends (or the cooldown runs out).
    // Targeted skills with hold-to-aim: the press starts aiming and the release casts.
    // The button casts at once with auto-aim (the cursor is on the button, not the floor).
    TargetDef target;
    const bool aimable = MouseAim::GetSettings().holdToAim && Targeted(player->GetWeapon(), target);
    if (MenuOpen())
    {
        m_Buffer = 0.0f;
        m_Aiming = false;
    }
    else
    {
        if (Input::GetKeyTrigger('Z') || Input::GetKeyTrigger(VK_MBUTTON))
        {
            if (aimable)
                m_Aiming = true;
            else
            {
                m_Buffer = 0.2f;
                m_AutoAim = false;
            }
        }
        if (clicked)
        {
            m_Buffer = 0.2f;
            m_AutoAim = true;
            m_Aiming = false;
        }
        if (m_Aiming)
        {
            if (!aimable || player->IsDead())
                m_Aiming = false;       // weapon swapped, option turned off, or dead: no cast
            else if (!SkillKeyHeld())
            {
                m_Aiming = false;       // released: cast at the spot
                m_Buffer = 0.2f;
                m_AutoAim = false;
            }
            else
                DrawAimPreview(*player);
        }
    }

    if (GamePaused())
        return;
    const float dt = 1.0f / 60.0f;
    m_Timer -= dt;
    UpdateEvents(*player, dt);

    if (m_Buffer > 0.0f && (m_Timer <= 0.0f || g_Settings.noCooldown) && !player->IsDead() && !player->IsDashing())
    {
        m_Buffer = 0.0f;
        Use(*player);
        m_AutoAim = false;
    }
    m_Buffer -= dt;
}

void WeaponSkills::DrawAimPreview(Player& player)
{
    TargetDef t;
    if (!Targeted(player.GetWeapon(), t))
        return;
    const WeaponDef& w = kWeapon[(int)player.GetWeapon()];
    const uint32_t rgb = ElemColor(w.elem, 0xb090ff);
    const Vector3 p = player.GetPosition();
    float tx, tz;
    if (player.GetWeapon() == WeaponId::MageStaff)
    {
        float d;
        const float a = player.AimPoint(t.reach, t.autoDistance, d);
        player.BlinkTarget(a, d, tx, tz);       // where the box test stops you
    }
    else
        player.ThrowTarget(t.reach, t.autoDistance, tx, tz);
    MouseAim::DrawThrowPreview(p.x, p.z, t.reach, tx, tz, t.radius, rgb);
}

// ---------------------------------------------------------------- the skills

namespace
{
    // The move each weapon skill plays (Player::PlaySkillMove) and about how long, from the clips the
    // classes already have: the overhead mining swing for slams, the heavy third swing for big
    // sweeps, the throw for thrown blades, the bow shot for bows, the staff sweep as a cast.
    // -1: none (Blizzard Step, a dash, has no clip).
    void SkillClip(WeaponId id, int& clip, float& duration)
    {
        duration = 0.5f;
        switch (id)
        {
        case WeaponId::WarriorSword:     clip = ClipLunge;   duration = 0.45f; break;   // Lunge
        case WeaponId::MinerPickaxe:     clip = ClipMine;    duration = 0.55f; break;   // Ground Slam
        case WeaponId::MageStaff:        clip = ClipAttack1; break;                     // Blink
        case WeaponId::RogueDaggers:     clip = ClipThrow;   duration = 0.4f;  break;   // Fan of Knives
        case WeaponId::EmberSword:       clip = ClipAttack3; break;                     // Flame Arc
        case WeaponId::CrystalBlade:     clip = ClipSkill;   duration = 0.6f;  break;   // Crystal Storm (the Warrior's spin)
        case WeaponId::QuarryAxe:        clip = ClipAttack3; break;                     // Earthsplitter
        case WeaponId::ThunderHammer:    clip = ClipMine;    duration = 0.55f; break;   // Thunderclap
        case WeaponId::BarbedSpear:      clip = ClipThrow;   duration = 0.45f; break;   // Javelin
        case WeaponId::RockbreakerMaul:  clip = ClipMine;    duration = 0.55f; break;   // Quake
        case WeaponId::FireStaff:        clip = ClipAttack1; break;                     // Meteor
        case WeaponId::FrostWand:        clip = ClipAttack1; break;                     // Ice Nova
        case WeaponId::SparkBow:         clip = ClipShoot;   break;                     // Volley
        case WeaponId::VenomBow:         clip = ClipShoot;   break;                     // Toxic Cloud
        default:                         clip = -1;          break;                     // Blizzard Step
        }
    }
}

void WeaponSkills::Use(Player& player)
{
    const WeaponId id = player.GetWeapon();
    const WeaponDef& w = kWeapon[(int)id];
    const WeaponSkillDef& skill = kWeaponSkill[(int)id];
    m_Timer = GetCooldown(player);

    Monsters* monsters = Manager::GetGameObj<Monsters>();
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    const Vector3 p = player.GetPosition();
    const float x = p.x, z = p.z;
    const uint32_t rgb = ElemColor(w.elem, 0xb090ff);
    const bool useMouse = !m_AutoAim;   // the button casts with auto-aim
    TargetDef target{};
    Targeted(id, target);
    DebugUI::Log("%s!", Tr(skill.name));
    {
        int clip;
        float duration;
        SkillClip(id, clip, duration);
        player.PlaySkillMove(clip, duration);   // the move first: the aim below may turn the player further
    }

    switch (id)
    {
    case WeaponId::WarriorSword:        // Lunge: dash 0.10 s at 24 tiles/s, 150% to each monster passed
        player.StartDash(player.AimAt(4.0f), 0.10f, 24.0f, player.RollSkillDamage(1.5f), 0.0f, 0.15f);
        break;

    case WeaponId::MinerPickaxe:        // Ground Slam: explosion at the player, r 1.7, 120%, mining x3
        if (projectiles)
            projectiles->QueueExplosion(x, z, 0.01f, 1.7f, player.RollSkillDamage(1.2f), player.GetMinePower() * 3.0f);
        VFX::RockSpikes(x, z, 1.7f, 12, true);
        break;

    case WeaponId::MageStaff:           // Blink: to the aim, up to 3.2 tiles, 0.3 s invincible
    {
        float d;
        const float a = player.AimPoint(target.reach, target.autoDistance, d, useMouse);
        const float fromX = x, fromZ = z;
        player.Blink(a, d, 0.3f);
        const Vector3 to = player.GetPosition();
        VFX::BlinkFx(fromX, fromZ, to.x, to.z);
        break;
    }

    case WeaponId::RogueDaggers:        // Fan of Knives: 10 bolts in a circle, speed 12, life 0.35 s, 80%
        if (projectiles)
        {
            const float dmg = player.RollSkillDamage(0.8f);
            for (int k = 0; k < 10; k++)
                projectiles->FireBolt(x, z, k * XM_2PI / 10.0f, dmg, player.GetMinePower() * 0.5f,
                    12.0f, 0, 0.0f, 0xe8e0d0, 0.35f, false, true);     // drawn as spinning knives
            VFX::KnifeFan(x, z);
        }
        break;

    case WeaponId::EmberSword:          // Flame Arc: arc 4.2 rad, reach 1.9 x Broad Blade, 180%
    {
        const float reach = 1.9f * player.GetArea();
        const float facing = player.AimAt(reach + 1.3f);
        if (monsters)
            monsters->HitInArc(x, z, facing, reach, 4.2f, player.RollSkillDamage(1.8f));
        if (map)
        {
            int hits[32];
            const int count = map->BlocksInArc(x, z, facing, reach, 4.2f, hits, 32);
            for (int k = 0; k < count; k++)
                player.MineTile(hits[k] % TileMap::W, hits[k] / TileMap::W, player.GetMinePower());
        }
        if (projectiles)
            projectiles->AddRing(x, z, reach, rgb, 0.3f);
        VFX::FlameArc(x, z, facing, reach, 4.2f);
        Lighting::Flash(x, 1.0f, z, 5.0f, rgb, 3.0f);
        Juice::Shake(0.12f);
        break;
    }

    case WeaponId::CrystalBlade:        // Crystal Storm: 8 slash waves in all directions
        if (projectiles)
        {
            const float dmg = player.RollSkillDamage(1.0f);
            for (int k = 0; k < 8; k++)
                projectiles->FireWave(x, z, k * XM_2PI / 8.0f, dmg, player.GetMinePower() * 0.5f);
        }
        break;

    case WeaponId::QuarryAxe:           // Earthsplitter: 4 soft blasts in a line, 0.95 apart, 0.08 s apart
    {
        const float a = player.AimAt(4.5f);
        const float dmg = player.RollSkillDamage(1.0f);
        for (int k = 0; k < 4; k++)
        {
            Event e{};
            e.kind = EventKind::SoftBlast;
            e.timer = 0.08f * k;
            e.x = x + cosf(a) * 0.95f * (k + 1);
            e.z = z + sinf(a) * 0.95f * (k + 1);
            e.radius = 0.85f;
            e.damage = dmg;
            e.mine = player.GetMinePower() * 1.5f;
            e.rgb = rgb;
            m_Events.push_back(e);
        }
        VFX::Fissure(x + cosf(a) * 0.4f, z + sinf(a) * 0.4f, x + cosf(a) * 4.2f, z + sinf(a) * 4.2f);
        break;
    }

    case WeaponId::ThunderHammer:       // Thunderclap: blast r 2.5, 160%; monsters within 2.8 stunned 1.2 s
        if (projectiles)
            projectiles->SoftBlast(x, z, 2.5f, player.RollSkillDamage(1.6f), rgb);
        if (monsters)
            monsters->StunInRadius(x, z, 2.8f, 1.2f, true);
        VFX::ThunderStrike(x, z, 2.5f);
        Lighting::Flash(x, 1.5f, z, 8.0f, rgb, 4.0f);
        Juice::Shake(0.25f);
        break;

    case WeaponId::BarbedSpear:         // Javelin: speed 16, pierces everything, life 0.7 s, 200%
        if (projectiles)
        {
            const float a = player.AimAt(9.0f);
            projectiles->FireBolt(x, z, a, player.RollSkillDamage(2.0f), player.GetMinePower(),
                16.0f, -1, 0.0f, rgb, 0.7f, false, false, true);           // drawn as a thrown spear
            VFX::Thrust(x, z, a, 1.6f, true, w.elem, true);                 // a big stab flash as it leaves
        }
        break;

    case WeaponId::RockbreakerMaul:     // Quake: breaks ore within 2.8 the pick allows; hits and stuns 1.4 s
    {
        if (monsters)
        {
            monsters->HitInRadius(x, z, 2.8f, player.RollSkillDamage(1.0f), 4.0f);
            monsters->StunInRadius(x, z, 2.8f, 1.4f);
        }
        if (map)
            for (int tz = (int)floorf(z - 2.8f); tz <= (int)floorf(z + 2.8f); tz++)
                for (int tx = (int)floorf(x - 2.8f); tx <= (int)floorf(x + 2.8f); tx++)
                {
                    const int grade = map->GetOreGrade(tx, tz);
                    if (grade < 0 || grade > player.GetPickTier())
                        continue;               // no ore, or the pick cannot mine it
                    const float dx = tx + 0.5f - x, dz = tz + 0.5f - z;
                    const float d = sqrtf(dx * dx + dz * dz);
                    if (d > 2.8f)
                        continue;
                    Event e{};
                    e.kind = EventKind::Mine;
                    e.timer = 0.07f * d;        // staggered: nearer ore breaks first
                    e.tileX = tx;
                    e.tileZ = tz;
                    m_Events.push_back(e);
                }
        if (projectiles)
            projectiles->AddRing(x, z, 2.8f, rgb, 0.5f);
        VFX::RockSpikes(x, z, 2.8f, 18, true);
        VFX::RockSpikes(x, z, 1.4f, 7, false, 0.05f);
        Juice::Shake(0.3f);
        break;
    }

    case WeaponId::FireStaff:           // Meteor: warning ring at the aim (up to 6 tiles; 4 auto), 0.45 s later r 2, 250%, mining x2
    {
        float mx, mz;
        player.ThrowTarget(target.reach, target.autoDistance, mx, mz, useMouse);
        if (projectiles)
        {
            projectiles->AddRing(mx, mz, 2.0f, rgb, 0.45f);
            projectiles->QueueExplosion(mx, mz, 0.45f, 2.0f, player.RollSkillDamage(2.5f), player.GetMinePower() * 2.0f);
        }
        VFX::MeteorMark(mx, mz, 2.0f, 0.45f);
        break;
    }

    case WeaponId::FrostWand:           // Ice Nova: 80% to all within 3.2, then frozen 2.2 s
        if (monsters)
        {
            monsters->HitInRadius(x, z, 3.2f, player.RollSkillDamage(0.8f), 3.0f);
            monsters->FreezeInRadius(x, z, 3.2f, 2.2f);
        }
        if (projectiles)
            projectiles->AddRing(x, z, 3.2f, rgb, 0.45f);
        VFX::IceNova(x, z, 3.2f);
        Lighting::Flash(x, 1.2f, z, 6.0f, rgb, 4.0f);
        break;

    case WeaponId::SparkBow:            // Volley: 5 arrows, 0.2 rad apart
        if (projectiles)
        {
            const float a = player.AimAt(7.0f);
            const float dmg = player.RollSkillDamage(1.0f);
            for (int k = -2; k <= 2; k++)
                projectiles->FireBolt(x, z, a + 0.2f * k, dmg, player.GetMinePower(),
                    w.boltSpeed, w.pierce, w.burst, rgb, 0.0f, true);
            VFX::BowRelease(x, z, a, w.elem, true);
        }
        break;

    case WeaponId::VenomBow:        // Toxic Cloud: r 1.7 at the aim (up to 5 tiles; 3 auto), 6 ticks every 0.5 s, 35% + poison
    {
        Event e{};
        e.kind = EventKind::CloudTick;
        e.timer = 0.0f;                 // first tick right away
        player.ThrowTarget(target.reach, target.autoDistance, e.x, e.z, useMouse);
        e.radius = 1.7f;
        e.damage = player.RollSkillDamage(0.35f);
        e.ticksLeft = 5;
        e.rgb = kElem[(int)Elem::Venom].color;
        m_Events.push_back(e);
        break;
    }

    case WeaponId::FrostfangDaggers:    // Blizzard Step: dash 0.15 s, freezes every monster passed 1.6 s
        VFX::IceBurst(x, z, 1.0f);
        player.StartDash(player.AimAt(4.0f), 0.15f, 24.0f, 0.0f, 1.6f, 0.2f);
        break;

    default:
        break;
    }
}

// ---------------------------------------------------------------- delayed parts

void WeaponSkills::UpdateEvents(Player& player, float dt)
{
    Monsters* monsters = Manager::GetGameObj<Monsters>();
    Projectiles* projectiles = Manager::GetGameObj<Projectiles>();
    for (size_t i = 0; i < m_Events.size();)
    {
        m_Events[i].timer -= dt;
        if (m_Events[i].timer > 0.0f)
        {
            i++;
            continue;
        }
        Event e = m_Events[i];
        m_Events[i] = m_Events.back();      // swap-and-pop before anything can add more
        m_Events.pop_back();

        switch (e.kind)
        {
        case EventKind::SoftBlast:
            if (projectiles)
                projectiles->SoftBlast(e.x, e.z, e.radius, e.damage, e.rgb, e.mine);
            VFX::RockSpikes(e.x, e.z, e.radius * 0.8f, 5, false);     // Earthsplitter
            break;
        case EventKind::Mine:
            player.MineTile(e.tileX, e.tileZ, 1.0e6f);     // breaks it outright (the pick was checked)
            break;
        case EventKind::CloudTick:
            if (monsters)
                monsters->HitInRadius(e.x, e.z, e.radius, e.damage, 0.0f, 0.0f, true, Elem::Venom);
            if (projectiles)
                projectiles->AddRing(e.x, e.z, e.radius, e.rgb, 0.5f);
            VFX::ToxicPuff(e.x, e.z, e.radius);
            Juice::Debris(e.x, 0.3f, e.z, e.rgb, 6, 0.5f);
            if (e.ticksLeft > 0)
            {
                e.ticksLeft--;
                e.timer = 0.5f;
                m_Events.push_back(e);
            }
            break;
        }
    }
}

// ---------------------------------------------------------------- the button

// Bottom centre: the skill's icon, then "Z  Skill name", with the cooldown as a fill behind the
// text. Clicking it casts.
void WeaponSkills::DrawButton(Player& player, bool& clicked)
{
    const WeaponSkillDef& skill = kWeaponSkill[(int)player.GetWeapon()];
    const float cd = std::max(0.01f, GetCooldown(player));
    const float left = GetTimer();
    const bool ready = left <= 0.0f || g_Settings.noCooldown;

    char label[96];
    if (ready)
        snprintf(label, sizeof(label), "Z  %s", Tr(skill.name));
    else
        snprintf(label, sizeof(label), "Z  %s  %.1fs", Tr(skill.name), left);

    // the icon at the left, the text after it (centred in the rest); wider than 270 px when the
    // text needs it. ###wskill: the same button while the countdown changes its text.
    const float s = UiScale();
    const float in = 5.0f * s;                          // the fill's inset from the torn edge
    const float iconSize = 44.0f * s - in * 2.0f - 2.0f * s;
    const float iconRoom = in + 4.0f * s + iconSize + 6.0f * s;
    // measured with the longest countdown, so the button does not change width as it counts
    char widest[96];
    snprintf(widest, sizeof(widest), "Z  %s  00.0s", Tr(skill.name));
    ImGui::PushFont(NULL, 18.0f);
    const float textW = ImGui::CalcTextSize(widest).x;
    ImGui::PopFont();
    const ImVec2 size(std::max(270.0f * s, iconRoom * 2.0f + textW), 44.0f * s);   // C9 UI scale
    ImGui::SetNextWindowPos(ImVec2((SCREEN_WIDTH - size.x) * 0.5f, SCREEN_HEIGHT - size.y - 14.0f));
    ImGui::SetNextWindowSize(size);
    ImGui::SetNextWindowBgAlpha(0.0f);
    ImGui::Begin("##weaponskill", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
    UiTheme::WindowFrame(0.96f);        // the torn parchment sheet
    ImGui::SetCursorPos(ImVec2(0.0f, 0.0f));

    // Cooldown fill under the button: grows from left to right as the skill comes back
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float fill = ready ? 1.0f : 1.0f - left / cd;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    // Treasure Map: on the parchment sheet, the fill in red (ready) or brown, a few pixels inside
    // the torn edge; the button's dashed red border on top
    draw->AddRectFilled(ImVec2(p0.x + in, p0.y + in), ImVec2(p0.x + in + (size.x - in * 2.0f) * fill, p0.y + size.y - in),
        ready ? IM_COL32(176, 42, 26, 90) : IM_COL32(106, 62, 24, 60), 2.0f);

    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(176, 42, 26, 40));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(176, 42, 26, 80));
    ImGui::PushStyleColor(ImGuiCol_Text, ready ? IM_COL32(58, 32, 16, 255) : IM_COL32(138, 106, 72, 255));
    ImGui::PushFont(NULL, 18.0f);
    // the text centred between the icon's room on each side (both sides alike, so it stays centred)
    std::string text = label;
    text += "###wskill";
    clicked = UiTheme::Button(text.c_str(), size.x, size.y, false);
    {
        // the skill's Deepvein icon at the left end (faded while it cools down)
        const float x = p0.x + in + 4.0f * s, y = p0.y + (size.y - iconSize) * 0.5f;
        UiTheme::GameIcon(draw, UiTheme::GameIconName(skill.name), x, y, x + iconSize, y + iconSize, ready ? 1.0f : 0.55f);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", Tr(skill.description));
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    ImGui::End();
}
