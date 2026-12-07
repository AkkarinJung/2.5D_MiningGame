#pragma once
#include "Scene.h"

struct ImDrawList;

class TitleStage;
class OptionsMenu;

// The title screen (the first scene): a looping 3D dungeon scene (TitleStage) with the logo on top.
// It never stops moving: when the scene's loop ends it fades to black and starts again.
// A menu (Start / Options / Exit) is picked with the arrow keys or W/S and Enter, or the mouse.
class Title : public Scene
{
public:
	static void LoadAssets();	// the hero and dungeon models (called from Init)

	void Init() override;
	void Uninit() override;
	void Update() override;
	void Draw() override;

private:
	void UpdateMenu();
	void DrawOverlay();			// logo, menu and fades (ImGui draw list, over the 3D scene)
	void DrawMenu(ImDrawList* draw, float block);
	void DrawGrabHint(ImDrawList* draw);	// the ring on what the mouse can drag, and the hint line

	enum MenuItem { kStart, kOptions, kExit, kMenuCount };

	TitleStage* m_Stage = nullptr;
	OptionsMenu* m_Options = nullptr;	// the game's options window, opened from the menu
	bool m_OptionsWasOpen = false;		// it was open last frame (its closing Esc is not for the menu)
	bool m_Leaving = false;
	int m_Choice = kStart;		// the highlighted menu item
	int m_Chosen = -1;			// the item picked (-1: none yet); acted on once the fade out ends
	float m_LeaveTime = 0.0f;	// seconds since it was picked
	float m_MenuFade = 0.0f;	// 0 -> 1 as the menu appears (it stays up once shown)
	float m_ItemTop[kMenuCount] = {};	// each item's box on screen (for the mouse)
	float m_ItemBottom[kMenuCount] = {};
	float m_ItemHalfWidth = 0.0f;
	float m_PlateTop = 0.0f, m_PlateBottom = 0.0f, m_PlateHalfWidth = 0.0f;	// the menu's backing plate (the mouse is the menu's there)
	bool m_MenuShown = false;
};
