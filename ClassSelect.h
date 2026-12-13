#pragma once
// ClassSelect: the scene between Title and Game where the player picks a class.
// The cards are Dear ImGui for now (the pixel-font game UI replaces them later); above each card
// its hero stands in 3D (ClassShowcase).
#include "Scene.h"

class ClassShowcase;

class ClassSelect : public Scene
{
private:
    bool m_Chosen = false;
    int  m_PadSel = 0;                      // the class the controller points at (left / right, A chooses)
    ClassShowcase* m_Showcase = nullptr;

    void Choose(int index);

public:
    static void LoadAssets();       // Loading::Go(new ClassSelect(), ClassSelect::LoadAssets): the heroes
    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
};

