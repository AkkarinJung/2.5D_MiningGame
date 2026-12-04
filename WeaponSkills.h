#pragma once
// WeaponSkills (C7): the held weapon's second skill. Z, middle click, or the skill button at the
// bottom of the screen. Meteor, Toxic Cloud and Blink land where you aim: hold Z or the middle
// button to see the spot (MouseAim::DrawThrowPreview), release to cast. One shared cooldown timer for all weapons, so swapping right after a
// cast gives no free second cast; the cooldown is the held weapon's skill time x Focus.
// Every skill hit goes through Monsters with attack = true, so it carries the weapon's element.
// Delayed parts (Earthsplitter blasts, Quake breaks, Toxic Cloud ticks) wait in a small queue.

#include "GameObject.h"
#include "WeaponData.h"
#include <vector>
#include <cstdint>

class Player;

class WeaponSkills : public GameObject
{
public:
    struct Settings
    {
        bool noCooldown = false;            // debug (F1 -> Weapons)
    };

private:
    enum class EventKind : uint8_t { SoftBlast, Mine, CloudTick };
    struct Event
    {
        EventKind kind;
        float timer;                        // seconds until it happens
        float x, z, radius, damage, mine;
        int   ticksLeft;                    // CloudTick: ticks after this one
        int   tileX, tileZ;                 // Mine
        uint32_t rgb;
    };

    float m_Timer = 0.0f;                   // > 0: skills on cooldown
    float m_Buffer = 0.0f;                  // > 0: a press is waiting (hit-stop freeze, or cooldown about to end)
    bool  m_Aiming = false;                 // Z / middle button held on a targeted skill: showing where it lands
    bool  m_AutoAim = false;                // the waiting press came from the button: ignore the cursor
    std::vector<Event> m_Events;
    uint32_t m_Seed = 0;                    // floor the queued events belong to

    void Use(Player& player);
    void UpdateEvents(Player& player, float dt);
    void DrawButton(Player& player, bool& clicked);
    void DrawAimPreview(Player& player);    // reach and landing circles of the targeted skill

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    float GetTimer() const { return m_Timer > 0.0f ? m_Timer : 0.0f; }
    float GetCooldown(const Player& player) const;      // the held weapon's, after Focus
    void  ResetCooldown() { m_Timer = 0.0f; }

    static Settings& GetSettings();
};
