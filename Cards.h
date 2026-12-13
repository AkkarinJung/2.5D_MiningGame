#pragma once
// Cards: the level-up card pick and the player's deck.
// Each level-up (from monster kills, C4) queues a pick tagged with the monster that caused it;
// its card tier sets the rarity odds. While a pick is open the game is paused and 3 cards are
// offered, shifted rarer by level and Prospector. (C2: mining no longer gives level-ups.)

#include "GameObject.h"
#include "CardData.h"
#include "MonsterData.h"
#include <vector>
#include <random>

struct ID3D11ShaderResourceView;

struct PendingPick
{
    int  grade;             // rarity row: the monster's card tier
    int  level;             // the level just reached
    MonsterType killer;     // the monster that caused it
};

class Cards : public GameObject
{
private:
    std::vector<PendingPick> m_Pending;
    int m_Deck[kCardCount] = {};        // copies owned of each card
    std::mt19937 m_Rng;

    bool m_HandOpen = false;            // the current pick has been dealt
    int  m_Hand[4] = {};
    int  m_HandSize = 0;
    float m_Odds[3] = {};
    float m_DealTime = 0.0f;            // seconds since the hand was dealt (the deal-out animation)
    int   m_PadSel = 0;                 // the card the controller points at (left / right, A takes it)

    float CardProgress(int slot) const; // 0 = not out yet .. 1 = landed (can be taken)

    // Card art (asset/texture/CARD_UI), loaded in Init. Any that fail to load are skipped when drawn.
    ID3D11ShaderResourceView* m_Frame[3] = {};      // card frame per rarity (common, rare, epic)
    ID3D11ShaderResourceView* m_RarityGem[3] = {};  // small gem in the top-right corner
    ID3D11ShaderResourceView* m_KeyGem[4] = {};     // numbered gem 1..4 in the top-left corner (the key)
    ID3D11ShaderResourceView* m_Icon[10] = {};      // picture in the card's window (CardIcon in Cards.cpp)
    ID3D11ShaderResourceView* m_Glow = nullptr;     // glow behind the card under the mouse
    void DrawCard(int slot, float x, float y, float scale, float alpha, bool hovered);

    void DealHand(const PendingPick& pick);
    void Choose(int slot);

public:
    void Init() override;
    void Uninit() override;
    void Update() override;

    void QueueKillLevelUp(MonsterType killer, int level)
    {
        m_Pending.push_back({ kMonster[(int)killer].cardTier, level, killer });
    }
    void Grant(CardId id);              // apply a card and add it to the deck (also used by the debug panel)
    void ClearAll();                    // the tutorial's end: no cards owned, no pick waiting (Player undoes the effects)

    int  Owned(CardId id) const { return m_Deck[(int)id]; }
    int  TotalOwned() const
    {
        int n = 0;
        for (int c : m_Deck)
            n += c;
        return n;
    }
    bool IsPicking() const { return !m_Pending.empty(); }

    // The card's picture (the level-up card's icon) as a UI image in (x0, y0)-(x1, y1); the C menu's Cards tab
    void DrawIcon(struct ImDrawList* draw, CardId id, float x0, float y0, float x1, float y1) const;

    // Rarity odds (common, rare, epic) for rarity row `grade` (a monster card tier; the rows live
    // in OreData.h), shifted rarer by 0.03 per level above 1 and by Prospector.
    void OddsFor(int grade, int level, float out[3]) const;
};

