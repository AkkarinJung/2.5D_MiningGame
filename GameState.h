#pragma once
// GameState.h: run-wide flags shared by the game systems.

// A level-up card pick is open (set by Cards).
inline bool& CardPickOpen()
{
    static bool open = false;
    return open;
}

// The stairs, restart or death prompt is open (set by Prompts).
inline bool& PromptOpen()
{
    static bool open = false;
    return open;
}

// Player, Monsters and Projectiles skip their update while this is true; drawing continues.
// Hit-stop (juice): seconds left of a short freeze on big hits (set by Juice)
inline float& HitStopTimer()
{
    static float seconds = 0.0f;
    return seconds;
}

// The craft menu (C key, Crafting Update C3) is open.
inline bool& CraftMenuOpen()
{
    static bool open = false;
    return open;
}

// The options menu (Esc, C9) is open.
inline bool& OptionsOpen()
{
    static bool open = false;
    return open;
}

// A menu or prompt is open (GamePaused without the hit-stop freeze)
inline bool MenuOpen()
{
    return CardPickOpen() || PromptOpen() || CraftMenuOpen() || OptionsOpen();
}

inline bool GamePaused()
{
    return CardPickOpen() || PromptOpen() || CraftMenuOpen() || OptionsOpen() || HitStopTimer() > 0.0f;
}

// Counts for the current run, shown on the death and restart prompts (Crafting Update C4).
// Reset when a run starts (Game::Init); Player counts kills, Crafting counts crafts.
struct RunStats
{
    int kills = 0;
    int itemsCrafted = 0;
    int weaponsCrafted = 0;
};

inline RunStats& CurrentRun()
{
    static RunStats stats;
    return stats;
}

// The tutorial is running: every run starts in the town with "Tutorial: Play / Skip" (Prompts).
// Play puts copper ore and three slimes in the town; until the gate takes you into the dungeon
// nothing is recorded, dying puts you back at the start and crafting shows only the beginner
// lamp. Cleared on Skip, on entering the dungeon and when a run starts (Game::Init).
inline bool& TutorialRun()
{
    static bool tutorial = false;
    return tutorial;
}
