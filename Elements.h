#pragma once
// Elements (C6): the F1-tunable element numbers, weakness multipliers, chain-lightning lines
// and the weakness markers over monsters. Every player hit carries the held weapon's element;
// the status effects themselves (burn, chill/freeze, poison, stagger) live on each Monster and
// are applied in Monsters::Damage. Lines and markers are drawn with ImGui's background list,
// like the HUD's floating labels, so they need no shaders of their own.

#include "GameObject.h"
#include "ElementData.h"
#include "MonsterData.h"

class Elements : public GameObject
{
public:
    struct Settings : ElementTuning
    {
        bool showMarkers = true;            // diamonds in the weak element's colour (Options later)
        float markerRange = 8.0f;           // tiles from the player
    };

private:
    void DrawLines(float dt);
    void DrawMarkers();

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    static Settings& GetSettings();
    // 1.5 against the monster's weak element, 0.4 against its resisted one, else 1
    static float Multiplier(MonsterType type, Elem elem);
    static uint32_t Color(Elem elem) { return kElem[(int)elem].color; }
    // A jagged lightning line from (x0, z0) to (x1, z1), shown for chainDrawTime seconds
    static void AddLightning(float x0, float z0, float x1, float z1);
};
