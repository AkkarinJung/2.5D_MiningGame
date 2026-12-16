// Cards.cpp
// Odds, dealing (shared + class cards, stack limits, no duplicates in one hand, rarity
// fallback, class-only epics favoured 40% of the time) and the pick window.
// The pick screen draws real cards from the art in asset/texture/CARD_UI with ImGui's draw list:
// a frame per rarity, an icon, the name, rarity strip and text, the key gem and a glow under the mouse.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "input.h"
#include "Cards.h"
#include "OptionsMenu.h"
#include "Player.h"
#include "OreData.h"
#include "GameState.h"
#include "DebugUI.h"
#include "Text.h"
#include <algorithm>
#include <cfloat>

#include "imgui/imgui.h"

namespace
{
    // Deal-out animation: the cards come out one after another, slide up into place and fade in.
    // A card can only be taken once it has landed, so a key or click held from the fight does not
    // pick one before the player has read them. Real time (ImGui's delta): the game is paused.
    const float kDealGap   = 0.12f;     // seconds between one card and the next
    const float kDealSlide = 0.25f;     // seconds for one card to slide in
    const float kDealRise  = 40.0f;     // pixels a card rises (x UI scale)
    const float kFlashTime = 0.45f;     // rare / epic cards flash in their colour as they land

    float EaseOutCubic(float t) { t = 1.0f - t; return 1.0f - t * t * t; }

    // ---- Card art. The frames are 180 x 252; every position below is in those frame pixels
    const float kCardW = 180.0f, kCardH = 252.0f;
    const float kCardScale = 1.35f;     // frame pixels -> screen pixels (x UI scale)
    const float kCardGap = 36.0f;       // screen pixels between cards (x UI scale)
    const float kHoverLift = 12.0f;     // a card under the mouse rises this much (x UI scale)

    const wchar_t* const kFrameFile[3] = {
        L"asset\\texture\\CARD_UI\\frames\\frame_creature_common.png",
        L"asset\\texture\\CARD_UI\\frames\\frame_creature_rare.png",
        L"asset\\texture\\CARD_UI\\frames\\frame_creature_epic.png" };
    const wchar_t* const kRarityGemFile[3] = {
        L"asset\\texture\\CARD_UI\\rarity_gems\\rarity_common.png",
        L"asset\\texture\\CARD_UI\\rarity_gems\\rarity_rare.png",
        L"asset\\texture\\CARD_UI\\rarity_gems\\rarity_epic.png" };
    const wchar_t* const kKeyGemFile[4] = {
        L"asset\\texture\\CARD_UI\\cost_gems\\cost_1.png", L"asset\\texture\\CARD_UI\\cost_gems\\cost_2.png",
        L"asset\\texture\\CARD_UI\\cost_gems\\cost_3.png", L"asset\\texture\\CARD_UI\\cost_gems\\cost_4.png" };
    enum CardIcon { IconAttack, IconHealth, IconSpeed, IconEnergy, IconDrop, IconDefense, IconMagic, IconCoin, IconFlame, IconSkull, kIconCount };
    const wchar_t* const kIconFile[kIconCount] = {
        L"asset\\texture\\CARD_UI\\icons\\icon_attack.png", L"asset\\texture\\CARD_UI\\icons\\icon_health.png",
        L"asset\\texture\\CARD_UI\\icons\\icon_speed.png",  L"asset\\texture\\CARD_UI\\icons\\icon_energy.png",
        L"asset\\texture\\CARD_UI\\icons\\icon_drop.png",   L"asset\\texture\\CARD_UI\\icons\\icon_defense.png",
        L"asset\\texture\\CARD_UI\\icons\\icon_magic.png",  L"asset\\texture\\CARD_UI\\icons\\icon_coin.png",
        L"asset\\texture\\CARD_UI\\icons\\icon_flame.png",  L"asset\\texture\\CARD_UI\\icons\\icon_skull.png" };

    // The picture on each card
    int IconFor(CardId id)
    {
        switch (id)
        {
        case CardId::HeavyArm: case CardId::KeenEdge: case CardId::TwinStrike:          return IconAttack;
        case CardId::ToughHide: case CardId::SecondWind:                                return IconHealth;
        case CardId::FleetFoot:                                                         return IconSpeed;
        case CardId::QuickHands: case CardId::Focus:                                    return IconEnergy;
        case CardId::PotionPouch: case CardId::Leech:                                   return IconDrop;
        case CardId::IronSkin: case CardId::Thorns:                                     return IconDefense;
        case CardId::BroadBlade: case CardId::SwordWave: case CardId::SplitBolt:        return IconMagic;
        case CardId::Prospector: case CardId::Motherlode:                               return IconCoin;
        case CardId::BigBomb: case CardId::Aftershock: case CardId::ChainBlast:         return IconFlame;
        case CardId::Executioner: case CardId::VenomBlade:                              return IconSkull;
        default:                                                                        return IconMagic;
        }
    }

    ID3D11ShaderResourceView* LoadTexture(const wchar_t* path)
    {
        ID3D11ShaderResourceView* srv = nullptr;
        TexMetadata metadata;
        ScratchImage image;
        if (SUCCEEDED(LoadFromWICFile(path, WIC_FLAGS_NONE, &metadata, image)))
            CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(), image.GetImageCount(), metadata, &srv);
        return srv;
    }

    void Release(ID3D11ShaderResourceView*& srv)
    {
        if (srv)
            srv->Release();
        srv = nullptr;
    }

    void DrawImage(ImDrawList* draw, ID3D11ShaderResourceView* srv, ImVec2 a, ImVec2 b, float alpha)
    {
        if (srv)
            draw->AddImage((ImTextureID)(intptr_t)srv, a, b, ImVec2(0, 0), ImVec2(1, 1),
                IM_COL32(255, 255, 255, (int)(alpha * 255.0f)));
    }

    ImU32 Col(float r, float g, float b, float a)
    {
        return ImGui::GetColorU32(ImVec4(r, g, b, a));
    }

    // Text centred on x at height y (top), shrunk to fit maxWidth, with a 1-pixel shadow if shadow > 0
    void CenterText(ImDrawList* draw, float size, float x, float y, float maxWidth, ImU32 col, const char* text, float shadow = 0.0f)
    {
        ImFont* font = ImGui::GetFont();
        ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        if (ts.x > maxWidth && ts.x > 0.0f)
        {
            size *= maxWidth / ts.x;
            ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        }
        const ImVec2 pos(x - ts.x * 0.5f, y);
        if (shadow > 0.0f)
            draw->AddText(font, size, ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, (int)(shadow * 230.0f)), text);
        draw->AddText(font, size, pos, col, text);
    }
}

float Cards::CardProgress(int slot) const
{
    const float t = (m_DealTime - kDealGap * slot) / kDealSlide;
    return std::min(1.0f, std::max(0.0f, t));
}

void Cards::Init()
{
    m_Layer = 4;
    m_Rng.seed(std::random_device{}());
    m_Pending.reserve(8);
    CardPickOpen() = false;

    for (int r = 0; r < 3; r++)
    {
        m_Frame[r] = LoadTexture(kFrameFile[r]);
        m_RarityGem[r] = LoadTexture(kRarityGemFile[r]);
    }
    for (int k = 0; k < 4; k++)
        m_KeyGem[k] = LoadTexture(kKeyGemFile[k]);
    for (int i = 0; i < kIconCount; i++)
        m_Icon[i] = LoadTexture(kIconFile[i]);
    m_Glow = LoadTexture(L"asset\\texture\\CARD_UI\\slots\\slot_highlight.png");
}

void Cards::Uninit()
{
    for (auto& t : m_Frame) Release(t);
    for (auto& t : m_RarityGem) Release(t);
    for (auto& t : m_KeyGem) Release(t);
    for (auto& t : m_Icon) Release(t);
    Release(m_Glow);
    GameObject::Uninit();
}

void Cards::OddsFor(int grade, int level, float out[3]) const
{
    const Player* player = Manager::GetGameObj<Player>();
    const float luck = player ? player->GetLuck() : 0.0f;
    grade = std::min(std::max(grade, 0), kOreCount - 1);

    // Monster card tiers 0-2 use the same rows as copper, silver and gold ore
    float w[3] = { (float)kOre[grade].cardWeights[0], (float)kOre[grade].cardWeights[1],
                   (float)kOre[grade].cardWeights[2] };
    const float shift = std::min(0.85f, luck + 0.03f * (level - 1));
    const float moved = w[0] * shift;
    w[0] -= moved;
    w[1] += moved * 0.6f;
    w[2] += moved * 0.4f;
    const float total = w[0] + w[1] + w[2];
    for (int i = 0; i < 3; i++)
        out[i] = w[i] / total;
}

void Cards::DealHand(const PendingPick& pick)
{
    const Player* player = Manager::GetGameObj<Player>();
    const int cls = player ? (int)player->GetClass() : -1;

    OddsFor(pick.grade, pick.level, m_Odds);

    // Pool: shared cards plus this class's cards, minus any at their stack limit
    int pool[kCardCount];
    int poolSize = 0;
    for (int i = 0; i < kCardCount; i++)
    {
        const CardDef& c = kCard[i];
        if (c.onlyFor != -1 && c.onlyFor != cls)
            continue;
        if (c.maxStacks > 0 && m_Deck[i] >= c.maxStacks)
            continue;
        pool[poolSize++] = i;
    }

    const int wanted = (player && cls >= 0) ? kClass[cls].cardChoices : 3;
    m_HandSize = 0;
    for (int k = 0; k < wanted && poolSize > 0; k++)
    {
        const float roll = std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng);
        const int rarity = roll < m_Odds[0] ? 0 : (roll < m_Odds[0] + m_Odds[1] ? 1 : 2);

        // Options of the rolled rarity; fall back to the next lower rarity if none are left
        int options[kCardCount];
        int count = 0;
        for (int r = rarity; r >= 0 && count == 0; r--)
            for (int p = 0; p < poolSize; p++)
                if ((int)kCard[pool[p]].rarity == r)
                    options[count++] = pool[p];
        if (count == 0)
            for (int p = 0; p < poolSize; p++)
                options[count++] = pool[p];

        // On an epic roll, offer only class-only epics 40% of the time
        if (rarity == 2 && std::uniform_real_distribution<float>(0.0f, 1.0f)(m_Rng) < 0.4f)
        {
            int own[kCardCount];
            int ownCount = 0;
            for (int o = 0; o < count; o++)
                if (kCard[options[o]].onlyFor != -1)
                    own[ownCount++] = options[o];
            if (ownCount > 0)
            {
                std::copy(own, own + ownCount, options);
                count = ownCount;
            }
        }

        const int card = options[std::uniform_int_distribution<int>(0, count - 1)(m_Rng)];
        m_Hand[m_HandSize++] = card;

        // Never the same card twice in one hand
        for (int p = 0; p < poolSize; p++)
            if (pool[p] == card) { pool[p] = pool[--poolSize]; break; }
    }
    m_HandOpen = true;
    m_DealTime = 0.0f;
    m_PadSel = 0;
}

void Cards::Grant(CardId id)
{
    Player* player = Manager::GetGameObj<Player>();
    if (!player)
        return;
    player->ApplyCard(id);
    if (!kCard[(int)id].once)
        m_Deck[(int)id]++;
}

void Cards::ClearAll()
{
    for (int& n : m_Deck)
        n = 0;
    m_Pending.clear();
    m_HandOpen = false;
    m_HandSize = 0;
    CardPickOpen() = false;
}

void Cards::Choose(int slot)
{
    if (!m_HandOpen || slot < 0 || slot >= m_HandSize || CardProgress(slot) < 1.0f)
        return;                             // still being dealt
    const CardDef& c = kCard[m_Hand[slot]];
    Grant(c.id);
    DebugUI::Log("Took %s.", Tr(c.name));

    m_Pending.erase(m_Pending.begin());     // tiny queue; erase at the front is fine
    m_HandOpen = false;
}

void Cards::Update()
{
    CardPickOpen() = !m_Pending.empty();
    if (m_Pending.empty())
        return;

    if (!m_HandOpen)
        DealHand(m_Pending.front());
    m_DealTime += ImGui::GetIO().DeltaTime;

    for (int i = 0; i < m_HandSize; i++)
        if (Input::GetKeyTrigger((BYTE)('1' + i)))
        {
            Choose(i);
            return;
        }
    // the controller: D-pad / left stick left and right point at a card, A takes it once landed
    if (Input::GetKeyTrigger(VK_LEFT))
        m_PadSel = (m_PadSel + m_HandSize - 1) % std::max(1, m_HandSize);
    if (Input::GetKeyTrigger(VK_RIGHT))
        m_PadSel = (m_PadSel + 1) % std::max(1, m_HandSize);
    const bool padPoints = Input::UsingPad() && m_PadSel < m_HandSize;
    if (padPoints && Input::PadTrigger(Input::PadA) && CardProgress(m_PadSel) >= 1.0f)
    {
        Choose(m_PadSel);
        return;
    }

    // ---- the pick screen: a see-through window over the whole screen, the cards drawn on it
    const PendingPick& pick = m_Pending.front();
    const float ui = UiScale();         // C9 UI scale
    const float sw = (float)SCREEN_WIDTH, sh = (float)SCREEN_HEIGHT;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(sw, sh));
    ImGui::Begin("Level up", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(sw, sh), Col(0.0f, 0.0f, 0.0f, 0.55f));    // dim the game

    // card size: the frame scaled up, smaller if the hand would not fit across the screen
    float scale = kCardScale * ui;
    const float gap = kCardGap * ui;
    const float maxScale = (sw * 0.94f - gap * (m_HandSize - 1)) / (kCardW * std::max(1, m_HandSize));
    scale = std::min(scale, maxScale);
    const float cardW = kCardW * scale, cardH = kCardH * scale;
    const float handW = cardW * m_HandSize + gap * (m_HandSize - 1);

    // title, the reason and the odds, centred above the cards
    const float titleY = std::max(16.0f * ui, (sh - cardH) * 0.5f - 120.0f * ui);
    char line[256];
    snprintf(line, sizeof(line), Tr("Level %d! Choose a card"), pick.level);
    CenterText(draw, 34.0f * ui, sw * 0.5f, titleY, sw * 0.9f, Col(0.73f, 0.88f, 0.48f, 1.0f), line, 1.0f);
    snprintf(line, sizeof(line), Tr("You levelled up by slaying a %s. Tougher monsters mean rarer cards."),
        Tr(kMonster[(int)pick.killer].name));
    CenterText(draw, 18.0f * ui, sw * 0.5f, titleY + 46.0f * ui, sw * 0.9f, Col(0.92f, 0.80f, 0.62f, 1.0f), line, 1.0f);
    {
        // the three odds side by side, each in its rarity colour
        char odds[3][64];
        float widths[3], total = 0.0f;
        const float size = 18.0f * ui;
        for (int r = 0; r < 3; r++)
        {
            snprintf(odds[r], sizeof(odds[r]), "%s %d%%", Tr(kRarityName[r]), (int)(m_Odds[r] * 100.0f + 0.5f));
            widths[r] = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, odds[r]).x;
            total += widths[r] + (r > 0 ? 28.0f * ui : 0.0f);
        }
        float x = (sw - total) * 0.5f;
        for (int r = 0; r < 3; r++)
        {
            CenterText(draw, size, x + widths[r] * 0.5f, titleY + 76.0f * ui, FLT_MAX,
                Col(kRarityColor[r][0], kRarityColor[r][1], kRarityColor[r][2], 1.0f), odds[r], 1.0f);
            x += widths[r] + 28.0f * ui;
        }
    }

    // the cards: click one (or press its number) once it has landed
    int chosen = -1;
    const float cardTop = titleY + 120.0f * ui;
    for (int i = 0; i < m_HandSize; i++)
    {
        const float progress = CardProgress(i);
        const float ease = EaseOutCubic(progress);
        const bool landed = progress >= 1.0f;
        const float x = (sw - handW) * 0.5f + i * (cardW + gap);
        const float y = cardTop + (1.0f - ease) * kDealRise * ui;

        // the clickable area covers the card and the space it lifts into
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(ImVec2(x, y - kHoverLift * ui));
        ImGui::BeginDisabled(!landed);
        const bool clicked = ImGui::InvisibleButton("card", ImVec2(cardW, cardH + kHoverLift * ui));
        const bool hovered = landed && (padPoints ? i == m_PadSel : ImGui::IsItemHovered());
        ImGui::EndDisabled();
        ImGui::PopID();
        if (clicked && landed)
            chosen = i;

        if (progress > 0.0f)
            DrawCard(i, x, y - (hovered ? kHoverLift * ui : 0.0f), scale, ease, hovered);

        // rare / epic: a border in the rarity colour that fades out just after the card lands
        const CardDef& c = kCard[m_Hand[i]];
        const float sinceLanded = m_DealTime - kDealGap * i - kDealSlide;
        if (c.rarity != Rarity::Common && sinceLanded >= 0.0f && sinceLanded < kFlashTime)
        {
            const float* rc = kRarityColor[(int)c.rarity];
            const float a = 1.0f - sinceLanded / kFlashTime;
            const float pad = 6.0f * ui;
            const float top = y - (hovered ? kHoverLift * ui : 0.0f);
            draw->AddRect(ImVec2(x - pad, top - pad), ImVec2(x + cardW + pad, top + cardH + pad),
                Col(rc[0], rc[1], rc[2], a), 14.0f * scale, 0, 4.0f * ui);
        }
    }

    {
        // how to take a card, as key and button icons, centred under the cards
        char keys[48];
        snprintf(keys, sizeof(keys), "mL / [1] - [%d] {Take a card}", std::max(1, m_HandSize));
        const char* spec = padPoints ? "pLR {Choose}  pA {Take}" : keys;
        const float h = 24.0f * ui, w = UiTheme::IconsWidth(spec, h);
        const float x = sw * 0.5f - w * 0.5f, y = cardTop + cardH + 20.0f * ui;
        draw->AddRectFilled(ImVec2(x - 8.0f * ui, y - 3.0f * ui), ImVec2(x + w + 8.0f * ui, y + h + 3.0f * ui),
                            IM_COL32(0, 0, 0, 90), 6.0f * ui);
        UiTheme::DrawIcons(draw, x, y, spec, h, 0xccb899);
    }
    ImGui::End();

    if (chosen >= 0)
        Choose(chosen);                 // after the window: Choose closes the pick
}

// One card at (x, y) top-left, frame pixels x scale, faded by alpha (the deal-out)
void Cards::DrawIcon(ImDrawList* draw, CardId id, float x0, float y0, float x1, float y1) const
{
    // the card's Deepvein_UI icon (kCardIcon); the card's own picture if that is missing
    if (draw && !UiTheme::GameIcon(draw, kCardIcon[(int)id], x0, y0, x1, y1))
        DrawImage(draw, m_Icon[IconFor(id)], ImVec2(x0, y0), ImVec2(x1, y1), 1.0f);
}

void Cards::DrawCard(int slot, float x, float y, float scale, float alpha, bool hovered)
{
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const CardDef& c = kCard[m_Hand[slot]];
    const int r = (int)c.rarity;
    const float* rc = kRarityColor[r];
    auto P = [&](float fx, float fy) { return ImVec2(x + fx * scale, y + fy * scale); };   // frame pixels -> screen

    // shadow, and the glow behind the card under the mouse
    draw->AddRectFilled(P(6.0f, 10.0f), P(kCardW + 6.0f, kCardH + 10.0f), Col(0.0f, 0.0f, 0.0f, 0.45f * alpha), 14.0f * scale);
    if (hovered)
        DrawImage(draw, m_Glow, P(-12.0f, -12.0f), P(kCardW + 12.0f, kCardH + 12.0f), alpha);

    // the picture window (the frame is see-through there): a dark backdrop lit in the rarity colour
    draw->AddRectFilled(P(12.0f, 32.0f), P(168.0f, 140.0f), Col(0.07f, 0.06f, 0.07f, alpha));
    for (int k = 4; k >= 1; k--)
        draw->AddCircleFilled(P(90.0f, 86.0f), 16.0f * k * scale, Col(rc[0], rc[1], rc[2], 0.10f * alpha));
    const float iconHalf = (hovered ? 36.0f : 32.0f);
    const float gameHalf = iconHalf * 1.3f;     // the Deepvein icon has a clear margin in its cell
    const ImVec2 g0 = P(90.0f - gameHalf, 86.0f - gameHalf), g1 = P(90.0f + gameHalf, 86.0f + gameHalf);
    if (!UiTheme::GameIcon(draw, kCardIcon[(int)c.id], g0.x, g0.y, g1.x, g1.y, alpha))
        DrawImage(draw, m_Icon[IconFor(c.id)], P(90.0f - iconHalf, 86.0f - iconHalf), P(90.0f + iconHalf, 86.0f + iconHalf), alpha);

    // the frame over it; without the image, a plain box in the rarity colour
    if (m_Frame[r])
        DrawImage(draw, m_Frame[r], P(0.0f, 0.0f), P(kCardW, kCardH), alpha);
    else
    {
        draw->AddRect(P(0.0f, 0.0f), P(kCardW, kCardH), Col(rc[0], rc[1], rc[2], alpha), 10.0f * scale, 0, 4.0f * scale);
        draw->AddRectFilled(P(18.0f, 163.0f), P(162.0f, 236.0f), Col(0.90f, 0.84f, 0.69f, alpha), 4.0f * scale);
    }

    // name on the top bar, rarity (and class) on the coloured strip
    CenterText(draw, 11.5f * scale, x + 90.0f * scale, y + 12.5f * scale, 124.0f * scale,
        Col(0.20f, 0.14f, 0.10f, alpha), Tr(c.name));
    char strip[96];
    if (c.onlyFor >= 0)
        snprintf(strip, sizeof(strip), Tr("%s - %s only"), Tr(kRarityName[r]), Tr(kClass[c.onlyFor].name));
    else
        snprintf(strip, sizeof(strip), "%s", Tr(kRarityName[r]));
    CenterText(draw, 8.0f * scale, x + 90.0f * scale, y + 144.0f * scale, 140.0f * scale,
        Col(1.0f, 1.0f, 1.0f, alpha), strip, alpha);

    // the description on the parchment, wrapped; how many you own at the bottom
    const float textSize = 9.5f * scale;
    draw->AddText(ImGui::GetFont(), textSize, P(24.0f, 170.0f), Col(0.24f, 0.16f, 0.10f, alpha), Tr(c.description),
        nullptr, 132.0f * scale);
    if (m_Deck[m_Hand[slot]] > 0)
    {
        char owned[48];
        snprintf(owned, sizeof(owned), Tr("Owned x%d"), m_Deck[m_Hand[slot]]);
        CenterText(draw, 7.5f * scale, x + 90.0f * scale, y + 220.0f * scale, 130.0f * scale,
            Col(0.47f, 0.37f, 0.27f, alpha), owned);
    }

    // the key gem (1..4) top-left, the rarity gem top-right
    if (slot < 4)
        DrawImage(draw, m_KeyGem[slot], P(-6.0f, -8.0f), P(30.0f, 28.0f), alpha);
    DrawImage(draw, m_RarityGem[r], P(154.0f, 4.0f), P(176.0f, 26.0f), alpha);
}