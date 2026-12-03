#pragma once
#include "Scene.h"
class Game : public Scene
{
private:
    int m_RecordedFloor = 0;    // last floor sent to the save records

public:
	// The slow part of Init, run on the loading screen's worker thread (see Loading.h)
	static void LoadAssets();

	void Init() override;
	void Uninit() override;
	void Update() override;
	void Draw() override;
};

