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
#include <cstdio>

void Game::LoadAssets()
{
    Player::LoadAssets();               // the FBX imports and the model's textures: the slowest part
    VFX::PreloadTextures();             // the effect textures (decoded here, not after the fade)
    Monsters::LoadAssets();             // the 3D monster models and their textures
    // The nature models (started on the title screen; does nothing if they are already loaded or
    // loading). Waiting here keeps the spinner up: otherwise Game::Init would wait for them on
    // the main thread after the fade, with nothing drawn (a black screen).
    TownDecor::PreloadModels();
    ModelRenderer::WaitPreload();
}

namespace
{
    // Game::Init runs on the main thread after the loading screen faded out: until it returns
    // nothing is drawn. Each object's Init time goes to the VS Output window ("[Game::Init]"),
    // so anything slow there shows up and can move to Game::LoadAssets (the loading thread).
    double g_InitMs = 0.0;
    template<class F> auto Timed(const char* name, F add) -> decltype(add())
    {
        LARGE_INTEGER f, a, b;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&a);
        auto obj = add();
        QueryPerformanceCounter(&b);
        const double ms = (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart;
        g_InitMs += ms;
        char line[128];
        snprintf(line, sizeof(line), "[Game::Init] %-12s %7.1f ms\n", name, ms);
        OutputDebugStringA(line);
        return obj;
    }
}

void Game::Init()
{
    g_InitMs = 0.0;
    CurrentRun() = RunStats();          // fresh kill / craft counts for the new run
    TutorialRun() = false;              // Prompts asks Play / Skip in the town
    Timed("Camera", [] { return Manager::AddGameObj<Camera>(); });
    TileMap* map = Timed("TileMap", [] { return Manager::AddGameObj<TileMap>(); });
    Player* player = Timed("Player", [] { return Manager::AddGameObj<Player>(); });
    player->SetPosition(map->GetStartPosition());

    Timed("Monsters", [] { return Manager::AddGameObj<Monsters>(); });
    Timed("Projectiles", [] { return Manager::AddGameObj<Projectiles>(); });
    Timed("Pickups", [] { return Manager::AddGameObj<Pickups>(); });    // C1: loot on the floor, pulled into the bag
    Timed("Juice", [] { return Manager::AddGameObj<Juice>(); });      // debris, damage numbers, hit-stop, shake
    Timed("VFX", [] { return Manager::AddGameObj<VFX>(); });        // textured effects + sword trail (after Player: reads its pose)
    Timed("Elements", [] { return Manager::AddGameObj<Elements>(); });   // C6: chain-lightning lines
    Timed("Cards", [] { return Manager::AddGameObj<Cards>(); });      // after Player, so a level-up opens its pick the same frame
    Timed("Crafting", [] { return Manager::AddGameObj<Crafting>(); });   // C3: the craft menu (C)
    Timed("WeaponSkills", [] { return Manager::AddGameObj<WeaponSkills>(); }); // C7: weapon skill on Z / middle click / the skill button
    Timed("Prompts", [] { return Manager::AddGameObj<Prompts>(); });    // stairs, restart (R) and death screen
    Timed("OptionsMenu", [] { return Manager::AddGameObj<OptionsMenu>(); }); // C9: Esc options (after Prompts and Crafting: they get Esc first)

    Timed("Hud", [] { return Manager::AddGameObj<Hud>(); });        // HP, floor, pickaxe, level, skill, potions, bag, cards, log

    char total[96];
    snprintf(total, sizeof(total), "[Game::Init] total        %7.1f ms\n", g_InitMs);
    OutputDebugStringA(total);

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
    if (map->GetFloor() != m_RecordedFloor && !TutorialRun())     // the tutorial records nothing
    {
        m_RecordedFloor = map->GetFloor();
        SaveData::RecordFloor(player->GetClass(), m_RecordedFloor);
    }
}

void Game::Draw() {}