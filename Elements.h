#pragma once
// Elements (C6): the F1-tunable element numbers, weakness multipliers and chain-lightning lines.
// Every player hit carries the held weapon's element; the status effects themselves (burn,
// chill/freeze, poison, stagger) live on each Monster and are applied in Monsters::Damage.
// The lines are drawn with ImGui's background list, like the HUD's floating labels, so they
// need no shaders of their own.

#include "GameObject.h"
#include "ElementData.h"
#include "MonsterData.h"

class Elements : public GameObject
{
public:
    struct Settings : ElementTuning
    {
    };

private:
    void DrawLines(float dt);

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    static Settings& GetSettings();
    // 1.5 against the monster's weak element, 0.4 against its resisted one, else 1
    static float Multiplier(MonsterType type, Elem elem);
    static uint32_t Color(Elem elem) { return kElem[(int)elem].color; }
    // A jagged lightning line between two monsters, shown for chainDrawTime seconds. It follows
    // where they are drawn (Monsters::DrawPos by uid); a monster that dies keeps its last spot.
    static void AddLightning(uint32_t fromUid, float x0, float z0, uint32_t toUid, float x1, float z1);
};
