#include "Game.h"
#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "input.h"
#include "Camera.h"
#include "TileMap.h"
#include "Player.h"
#include "Fade.h"
#include "GameObject.h"
#include "Monsters.h"
#include "Projectiles.h"
#include "Pickups.h"
#include "Crafting.h"
#include "Elements.h"
#include "WeaponSkills.h"
#include "OptionsMenu.h"
#include "Cards.h"
#include "Prompts.h"
#include "Hud.h"
#include "Juice.h"
#include "VFX.h"
#include "GameState.h"
#include "SaveData.h"
#include "Lighting.h"
#include "TownDecor.h"
#include "modelRenderer.h"

void Game::LoadAssets()
{
    Player::LoadAssets();               // the FBX imports: the slowest part of starting a run
    // The nature models (started on the title screen; does nothing if they are already loaded or
    // loading). Waiting here keeps the spinner up: otherwise Game::Init would wait for them on
    // the main thread after the fade, with nothing drawn (a black screen).
    TownDecor::PreloadModels();
    ModelRenderer::WaitPreload();
}

void Game::Init()
{
    CurrentRun() = RunStats();          // fresh kill / craft counts for the new run
    Manager::AddGameObj<Camera>();
    TileMap* map = Manager::AddGameObj<TileMap>();
    Player* player = Manager::AddGameObj<Player>();
    player->SetPosition(map->GetStartPosition());

    Manager::AddGameObj<Monsters>();
    Manager::AddGameObj<Projectiles>();
    Manager::AddGameObj<Pickups>();    // C1: loot on the floor, pulled into the bag
    Manager::AddGameObj<Juice>();      // debris, damage numbers, hit-stop, shake
    Manager::AddGameObj<VFX>();        // textured effects + sword trail (after Player: reads its pose)
    Manager::AddGameObj<Elements>();   // C6: chain-lightning lines and weakness markers
    Manager::AddGameObj<Cards>();      // after Player, so a level-up opens its pick the same frame
    Manager::AddGameObj<Crafting>();   // C3: the craft menu (C)
    Manager::AddGameObj<WeaponSkills>(); // C7: weapon skill on Z / middle click / the skill button
    Manager::AddGameObj<Prompts>();    // stairs, restart (R) and death screen
    Manager::AddGameObj<OptionsMenu>(); // C9: Esc options (after Prompts and Crafting: they get Esc first)

    Manager::AddGameObj<Hud>();        // HP, floor, pickaxe, level, skill, potions, bag, cards, log

    Manager::AddGameObj<Fade>()->Init(false, nullptr);
}

void Game::Uninit()
{
    Lighting::ApplyFloorPreset(1);      // leaving the game from the town: back to the dark clear colour
}

void Game::Update()
{
    TileMap* map = Manager::GetGameObj<TileMap>();
    Player* player = Manager::GetGameObj<Player>();
    if (!map || !player)
        return;
    // Any new floor (stairs or the F1 "Next floor" button) updates the deepest-floor records
    if (map->GetFloor() != m_RecordedFloor)
    {
        m_RecordedFloor = map->GetFloor();
        SaveData::RecordFloor(player->GetClass(), m_RecordedFloor);
    }
}

void Game::Draw() {}