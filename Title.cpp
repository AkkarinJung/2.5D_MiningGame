#include "Title.h"
#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Polygon2D.h"
#include "input.h"
#include "Game.h"
#include "GameObject.h"
#include "Fade.h"
#include "ClassSelect.h"
#include "TownDecor.h"

void Title::Init()
{

	Manager::AddGameObj<Polygon2D>()->Init(0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, L"asset\\texture\\title.png");
	TownDecor::PreloadModels();		// nature models load in the background while the title is up
}


void Title::Uninit()
{

}

void Title::Update()
{
	if (Input::GetKeyTrigger(VK_RETURN))
	{
		//Manager::ChangeScene<Game>(3.0f);
		//Manager::AddGameObj<Fade>()->Init(true, new Game());
		Manager::AddGameObj<Fade>()->Init(true, new ClassSelect());
	}
}

void Title::Draw()
{

}