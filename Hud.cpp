// Hud.cpp
// Top-left panel: class, HP bar, potions, bag / floor, pickaxe, attack, mining, armor /
// level + XP bar,
// armor / skill cooldown bar / owned cards as coloured chips.
// Bottom-left: the last 4 log lines, newest on top, older ones fading.
// Bottom-right: key help.

#include "main.h"
#include "renderer.h"
#include "manager.h"
#include "Hud.h"
#include "OptionsMenu.h"
#include "Player.h"
#include "TileMap.h"
#include "Cards.h"
#include "OreData.h"
#include "DebugUI.h"
#include "Text.h"
#include "Camera.h"
#include "CraftData.h"
#include "Monsters.h"
#include "Pickups.h"
#include <cfloat>
#include <cmath>
#include <cstring>

#include "imgui/imgui.h"
#include "input.h"
#include "GameState.h"

namespace
{
    const ImVec4 kLamp(0.88f, 0.66f, 0.23f, 1.0f);
    const ImVec4 kHpRed(1.0f, 0.23f, 0.23f, 1.0f);       // Comic Noir red
    const ImVec4 kXpYellow(1.0f, 0.83f, 0.0f, 1.0f);     // Comic Noir yellow
    const ImVec4 kXp(0.73f, 0.88f, 0.48f, 1.0f);
    const ImVec4 kGem(0.44f, 0.86f, 0.92f, 1.0f);
    const ImVec4 kDim(0.61f, 0.55f, 0.48f, 1.0f);

    const ImGuiWindowFlags kOverlay = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBringToFrontOnFocus;

    // Comic Noir: a hard shadow in the bar's own colour under each bar
    void Bar(float fraction, const ImVec4& color, float width, const char* overlay,
             unsigned int shadowRgb = ComicNoir::kBlue)
    {
        ComicNoir::ItemShadow(width, ImGui::GetFrameHeight(), shadowRgb);
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, color);
        ImGui::ProgressBar(std::max(0.0f, std::min(1.0f, fraction)), ImVec2(width, 0.0f), overlay);
        ImGui::PopStyleColor();
    }

    // P3 ghost HP bar: the HP just lost stays as a pale segment, holds for a moment, then
    // drains away, so a hit reads clearly even in a busy fight
    float g_GhostHp = 1.0f;         // fraction shown by the ghost
    float g_GhostHold = 0.0f;       // seconds before it starts draining
    float g_LastHp = 1.0f;

    void HpBar(float fraction, float width, const char* overlay)
    {
        const float dt = std::min(0.1f, ImGui::GetIO().DeltaTime);   // drawn per frame, not per tick
        fraction = std::max(0.0f, std::min(1.0f, fraction));
        if (fraction >= g_GhostHp)
        {
            g_GhostHp = fraction;       // healing: no ghost
            g_GhostHold = 0.0f;
        }
        else
        {
            if (fraction < g_LastHp)
                g_GhostHold = 0.45f;    // a new hit restarts the hold
            if (g_GhostHold > 0.0f)
                g_GhostHold -= dt;
            else
                g_GhostHp = std::max(fraction, g_GhostHp - 0.6f * dt);
        }
        g_LastHp = fraction;

        Bar(fraction, kHpRed, width, "", ComicNoir::kRed);
        const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (g_GhostHp > fraction)
        {
            const float w = p1.x - p0.x;
            // bright while holding, then the normal pale colour while it drains
            const int alpha = g_GhostHold > 0.0f ? 230 : 160;
            draw->AddRectFilled(ImVec2(p0.x + w * fraction, p0.y + 1.0f), ImVec2(p0.x + w * g_GhostHp, p1.y - 1.0f),
                IM_COL32(255, 228, 200, alpha));
        }
        // the text on top (drawn here so the ghost never covers it)
        const ImVec2 ts = ImGui::CalcTextSize(overlay);
        const ImVec2 tp((p0.x + p1.x - ts.x) * 0.5f, (p0.y + p1.y - ts.y) * 0.5f);
        draw->AddText(ImVec2(tp.x + 1.0f, tp.y + 1.0f), IM_COL32(0, 0, 0, 200), overlay);
        draw->AddText(tp, ImGui::GetColorU32(ImGuiCol_Text), overlay);
    }

    // ---- the boss intro's WARNING banner, from the VFX pattern pack (Kenney, CC0): the diagonal
    // stripes (pattern_024) as hazard tape and the "!" sign (pattern_083). Both are black and
    // white; LoadMask turns them into white with alpha = brightness, so ImGui tints them.
    ID3D11ShaderResourceView* g_Stripes = nullptr;
    ID3D11ShaderResourceView* g_WarnSign = nullptr;
    const ImVec2 kSignUv0(70.0f / 256.0f, 68.0f / 256.0f), kSignUv1(199.0f / 256.0f, 192.0f / 256.0f);  // the middle sign

    ID3D11ShaderResourceView* LoadMask(const wchar_t* path)
    {
        TexMetadata meta;
        ScratchImage loaded, converted;
        if (FAILED(LoadFromWICFile(path, WIC_FLAGS_IGNORE_SRGB, &meta, loaded)))
            return nullptr;
        const Image* img = loaded.GetImage(0, 0, 0);
        if (img && img->format != DXGI_FORMAT_R8G8B8A8_UNORM)
            img = SUCCEEDED(Convert(*img, DXGI_FORMAT_R8G8B8A8_UNORM, TEX_FILTER_DEFAULT, TEX_THRESHOLD_DEFAULT,
                converted)) ? converted.GetImage(0, 0, 0) : nullptr;
        if (!img)
            return nullptr;
        std::vector<uint32_t> px(img->width * img->height);
        for (size_t y = 0; y < img->height; y++)
        {
            const uint8_t* row = img->pixels + y * img->rowPitch;
            for (size_t x = 0; x < img->width; x++)
            {
                const uint8_t* p = row + x * 4;
                const uint32_t a = (uint32_t)((p[0] + p[1] + p[2]) / 3) * p[3] / 255;
                px[y * img->width + x] = (a << 24) | 0x00FFFFFFu;
            }
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)img->width;
        td.Height = (UINT)img->height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = px.data();
        init.SysMemPitch = (UINT)img->width * 4;
        ID3D11Texture2D* texture = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        if (SUCCEEDED(Renderer::GetDevice()->CreateTexture2D(&td, &init, &texture)))
        {
            Renderer::GetDevice()->CreateShaderResourceView(texture, nullptr, &srv);
            texture->Release();
        }
        return srv;
    }

    // Turn the vertices added since start (the flat banner piece just drawn) about c: ImGui draws
    // text and images axis-aligned, so the diagonal banner is drawn flat and then rotated
    void RotateFrom(ImDrawList* draw, int start, ImVec2 c, float cs, float sn)
    {
        for (int i = start; i < draw->VtxBuffer.Size; i++)
        {
            ImVec2& p = draw->VtxBuffer[i].pos;
            const float x = p.x - c.x, y = p.y - c.y;
            p = ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs);
        }
    }

    // A strip of hazard tape from xa to xb at y (black with the red stripes, scrolled by sc)
    void Tape(ImDrawList* draw, float xa, float xb, float y, float h, float sc)
    {
        draw->AddRectFilled(ImVec2(xa, y), ImVec2(xb, y + h), IM_COL32(0, 0, 0, 255));
        if (!g_Stripes)
            return;
        const float tile = h * 2.0f;                // the top half of the pattern: tile x tile/2
        for (float x = xa - tile + sc; x < xb; x += tile)
            draw->AddImage((ImTextureID)(intptr_t)g_Stripes, ImVec2(x, y), ImVec2(x + tile, y + h),
                ImVec2(0.0f, 0.0f), ImVec2(1.0f, 0.5f), IM_COL32(230, 40, 40, 255));
    }

    // The WARNING banner while the boss intro runs (BossIntroTimer, GameState.h), on a diagonal
    // (kWarnAngle) across the lower part of the screen (kWarnY), clear of the boss. It slides in from the left while the camera goes to the boss,
    // holds (pulsing WARNING outlined in black like the attack outlines on the ground, "!" signs,
    // her name, hazard tape scrolling on both edges), then splits along its middle: the top half
    // slides out to the left, the bottom half to the right, and the boss is shown on her own until
    // the camera comes back.
    const float kWarnAngle = -0.21f;                // radians (about 12 degrees, rising to the right)
    const float kWarnY = 0.78f;                     // its centre, x the screen height: below the boss, who
                                                    // stands at the middle (feet) to about 0.23 (head) when zoomed in
    const float kWarnIn = 0.5f;                     // seconds to slide in
    const float kWarnOut0 = 1.6f, kWarnOut1 = 2.0f; // the split slides out between these
    float Ease(float x)
    {
        x = std::max(0.0f, std::min(1.0f, x));
        return x * x * (3.0f - 2.0f * x);
    }

    void DrawBossWarning(const char* name)
    {
        const float left = BossIntroTimer();
        const float e = kBossIntroTime - left;
        if (left <= 0.0f || e >= kWarnOut1)
            return;
        const float s = UiScale();
        const float t = (float)ImGui::GetTime();
        const float pulse = 0.75f + 0.25f * sinf(t * 9.0f);
        ImDrawList* draw = ImGui::GetForegroundDrawList();
        ImFont* font = ImGui::GetFont();

        const float L = sqrtf((float)SCREEN_WIDTH * SCREEN_WIDTH + (float)SCREEN_HEIGHT * SCREEN_HEIGHT) + 400.0f * s;
        const float in = -(1.0f - Ease(e / kWarnIn)) * L;                         // from the left
        const float out = Ease((e - kWarnOut0) / (kWarnOut1 - kWarnOut0)) * L;     // the split
        const ImVec2 c(SCREEN_WIDTH * 0.5f, SCREEN_HEIGHT * kWarnY);
        const float cs = cosf(kWarnAngle), sn = sinf(kWarnAngle);

        const char* word = "WARNING";
        const float wordSize = 64.0f * s, nameSize = 26.0f * s;
        const ImVec2 ws = font->CalcTextSizeA(wordSize, FLT_MAX, 0.0f, word);
        const ImVec2 ns = font->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, name);
        const float tape = 16.0f * s, pad = 8.0f * s;
        const float yTop = c.y - (pad + ws.y + pad + tape), yBottom = c.y + (pad + ns.y + pad + tape);
        const float scroll = fmodf(t * 70.0f * s, tape * 2.0f);
        const ImU32 band = IM_COL32(18, 4, 6, 225);

        // top half: tape, WARNING between two "!" signs
        {
            const int start = draw->VtxBuffer.Size;
            const float ox = in - out;
            draw->AddRectFilled(ImVec2(c.x - L * 0.5f + ox, yTop), ImVec2(c.x + L * 0.5f + ox, c.y), band);
            Tape(draw, c.x - L * 0.5f + ox, c.x + L * 0.5f + ox, yTop, tape, tape * 2.0f - scroll);
            const ImVec2 wp(c.x + ox - ws.x * 0.5f, c.y - pad - ws.y);
            const float o = 3.0f * s;
            for (int k = 0; k < 8; k++)
            {
                const float a = k * 0.785398f;
                draw->AddText(font, wordSize, ImVec2(wp.x + cosf(a) * o, wp.y + sinf(a) * o), IM_COL32(0, 0, 0, 255), word);
            }
            draw->AddText(font, wordSize, wp, IM_COL32(255, (int)(60 * pulse), (int)(50 * pulse), 255), word);
            if (g_WarnSign)
            {
                const float sign = 64.0f * s * (0.92f + 0.08f * pulse);
                const float gap = 28.0f * s;
                const float sy = wp.y + ws.y * 0.5f - sign * 0.5f;
                const ImU32 red = IM_COL32(240, 50, 45, (int)(255 * pulse));
                draw->AddImage((ImTextureID)(intptr_t)g_WarnSign, ImVec2(wp.x - gap - sign, sy), ImVec2(wp.x - gap, sy + sign),
                    kSignUv0, kSignUv1, red);
                draw->AddImage((ImTextureID)(intptr_t)g_WarnSign, ImVec2(wp.x + ws.x + gap, sy),
                    ImVec2(wp.x + ws.x + gap + sign, sy + sign), kSignUv0, kSignUv1, red);
            }
            RotateFrom(draw, start, c, cs, sn);
        }
        // bottom half: the boss's name in gold, tape
        {
            const int start = draw->VtxBuffer.Size;
            const float ox = in + out;
            draw->AddRectFilled(ImVec2(c.x - L * 0.5f + ox, c.y), ImVec2(c.x + L * 0.5f + ox, yBottom), band);
            const ImVec2 np(c.x + ox - ns.x * 0.5f, c.y + pad);
            draw->AddText(font, nameSize, ImVec2(np.x + 2.0f, np.y + 2.0f), IM_COL32(0, 0, 0, 220), name);
            draw->AddText(font, nameSize, np, IM_COL32(240, 200, 120, 255), name);
            Tape(draw, c.x - L * 0.5f + ox, c.x + L * 0.5f + ox, yBottom - tape, tape, scroll);
            RotateFrom(draw, start, c, cs, sn);
        }
    }
}

void Hud::Init()
{
    m_Layer = 4;
    g_GhostHp = g_LastHp = 1.0f;
    g_GhostHold = 0.0f;
    if (!g_Stripes)
        g_Stripes = LoadMask(L"asset\\VFX\\pattern_pack\\pattern_024.png");
    if (!g_WarnSign)
        g_WarnSign = LoadMask(L"asset\\VFX\\pattern_pack\\pattern_083.png");
}

void Hud::Uninit()
{
    if (g_Stripes)
        g_Stripes->Release();
    if (g_WarnSign)
        g_WarnSign->Release();
    g_Stripes = g_WarnSign = nullptr;
    GameObject::Uninit();
}

void Hud::Update()
{
    Player* player = Manager::GetGameObj<Player>();
    TileMap* map = Manager::GetGameObj<TileMap>();
    Cards* cards = Manager::GetGameObj<Cards>();
    if (!player || !map)
        return;

    const ClassDef& cls = kClass[(int)player->GetClass()];

    // ---- top-left status panel
    const float panelW = 470.0f * UiScale();                    // C9 UI scale
    ImGui::SetNextWindowPos(ImVec2(10.0f, 10.0f));
    ImGui::SetNextWindowSize(ImVec2(panelW, 0.0f));         // 0 height = fit the contents
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGui::Begin("##hud_status", nullptr, kOverlay);
    ComicNoir::WindowShadow();
    ImGui::PushFont(NULL, 18.0f);

    // Row 1: class, HP, potions
    ComicNoir::Title(Tr(cls.name));
    ImGui::SameLine(90.0f);
    char text[64];
    snprintf(text, sizeof(text), Tr("HP %d / %d"), std::max(0, player->GetHp()), player->GetMaxHp());
    HpBar((float)player->GetHp() / player->GetMaxHp(), 230.0f, text);    // P3: with the ghost of lost HP
    ImGui::SameLine();
    ImGui::Text(Tr("Potion x%d"), player->GetPotions());

    // Bag strip (C1): one box per slot, material colour + count
    {
        const Inventory& bag = player->GetBag();
        const float box = 26.0f, gap = 4.0f;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImGui::PushFont(NULL, 13.0f);
        for (int i = 0; i < bag.SlotCount(); i++)
        {
            if (i > 0)
            {
                ImGui::SameLine(0.0f, gap);
                if (ImGui::GetContentRegionAvail().x < box)
                    ImGui::NewLine();
            }
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 p1(p0.x + box, p0.y + box);
            ImGui::Dummy(ImVec2(box, box));
            const Inventory::Slot& s = bag.GetSlot(i);
            // Comic Noir: a blue hard shadow, a dark box, a white outline
            draw->AddRectFilled(ImVec2(p0.x + 3.0f, p0.y + 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f), IM_COL32(58, 176, 255, 255), 3.0f);
            draw->AddRectFilled(p0, p1, IM_COL32(26, 26, 34, 255), 3.0f);
            if (s.used)
            {
                // The item's own icon (its floor sprite); a colour square if the icons aren't loaded
                if (!Pickups::DrawIcon(draw, s.id, p0.x + 3, p0.y + 3, p1.x - 3, p1.y - 7))
                {
                    const uint32_t c = kMat[(int)s.id].color;
                    draw->AddRectFilled(ImVec2(p0.x + 4, p0.y + 4), ImVec2(p1.x - 4, p1.y - 9),
                        IM_COL32((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 255), 2.0f);
                }
                char n[8];
                snprintf(n, sizeof(n), "%d", s.n);
                const ImVec2 ts = ImGui::CalcTextSize(n);
                draw->AddText(ImVec2(p1.x - ts.x - 2, p1.y - ts.y), IM_COL32(240, 232, 220, 255), n);
            }
            draw->AddRect(p0, p1, IM_COL32(255, 255, 255, 255), 3.0f, 0, 2.0f);
        }
        ImGui::PopFont();
    }

    // Row 2: floor, pickaxe (C2), stats
    if (map->IsTown())
        ComicNoir::Title(TutorialRun() ? Tr("Tutorial") : Tr("Town"), 0xffffff);
    else
    {
        char floorText[32];
        snprintf(floorText, sizeof(floorText), Tr("Floor %d"), map->GetFloor());     // Japanese: B%dF
        ComicNoir::Title(floorText, 0xffffff);
    }
    ImGui::SameLine(90.0f);
    {
        // The pickaxe name in its tier's colour (stone grey, then copper, silver, gold, crystal)
        const int tier = player->GetPickTier();
        ImVec4 pickColor(0.62f, 0.62f, 0.66f, 1.0f);
        if (tier > 0)
        {
            const OreDef& o = kOre[std::min(tier - 1, kOreCount - 1)];
            pickColor = ImVec4(o.r, o.g, o.b, 1.0f);
        }
        ImGui::TextColored(pickColor, "%s", Tr(kPickTier[tier].name));
    }
    ImGui::SameLine();
    {
        // C5: the held weapon, "Name - Element" in the element colour
        const WeaponDef& w = player->GetWeaponDef();
        const uint32_t c = kElem[(int)w.elem].color;
        const ImVec4 col(((c >> 16) & 0xFF) / 255.0f, ((c >> 8) & 0xFF) / 255.0f, (c & 0xFF) / 255.0f, 1.0f);
        if (w.elem == Elem::None)
            ImGui::TextColored(col, "%s", Tr(w.name));
        else
            ImGui::TextColored(col, "%s \xC2\xB7 %s", Tr(w.name), Tr(kElem[(int)w.elem].name));
    }
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Atk"));
    ImGui::SameLine();
    ImGui::Text("%.0f", player->GetAttack());
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Mine"));
    ImGui::SameLine();
    ImGui::Text("%.0f", player->GetMinePower());
    ImGui::SameLine();
    ImGui::TextColored(kDim, "%s", Tr("Armor"));
    ImGui::SameLine();
    ImGui::Text("%d", player->GetArmor());


    // Row 2b (C4): combat level + XP bar
    {
        const int lvNeed = XpToNextLevel(player->GetLevel());
        ImGui::TextColored(kDim, "%s", Tr("Level"));
        ImGui::SameLine(90.0f);
        ImGui::TextColored(kLamp, "%d", player->GetLevel());
        ImGui::SameLine();
        char xpText[32];
        snprintf(xpText, sizeof(xpText), "%d / %d XP", player->GetXp(), lvNeed);
        Bar((float)player->GetXp() / lvNeed, kXpYellow, -1.0f, xpText, ComicNoir::kYellow);
    }

    // Row 3: skill cooldown
    const float left = std::max(0.0f, player->GetSkillTimer());
    if (left > 0.0f)
        snprintf(text, sizeof(text), "%s  %.1fs", Tr(cls.skillName), left);
    else
        snprintf(text, sizeof(text), Tr("%s  ready"), Tr(cls.skillName));
    Bar(1.0f - left / player->GetSkillCooldown(), left > 0.0f ? kDim : kGem, -1.0f, text);

    // Row 4+: owned cards as chips, wrapped to the panel width
    if (cards && cards->TotalOwned() > 0)
    {
        ImGui::PushFont(NULL, 15.0f);
        bool first = true;
        for (int i = 0; i < kCardCount; i++)
        {
            const int owned = cards->Owned((CardId)i);
            if (owned <= 0)
                continue;
            char chip[48];
            if (owned > 1)
                snprintf(chip, sizeof(chip), "%s x%d", Tr(kCard[i].name), owned);
            else
                snprintf(chip, sizeof(chip), "%s", Tr(kCard[i].name));

            const float w = ImGui::CalcTextSize(chip).x;
            if (!first)
            {
                ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::GetContentRegionAvail().x < w)
                    ImGui::NewLine();           // wrap to the next row
            }
            const float* rc = kRarityColor[(int)kCard[i].rarity];
            ImGui::TextColored(ImVec4(rc[0], rc[1], rc[2], 1.0f), "%s", chip);
            first = false;
        }
        ImGui::PopFont();
    }
    else
        ImGui::TextColored(kDim, "%s", Tr("No cards yet. Defeat monsters to level up and pick one."));

    ImGui::PopFont();
    ImGui::End();

    // ---- bottom-left message log: 4 lines, newest on top, older ones fade
    ImGui::SetNextWindowPos(ImVec2(10.0f, SCREEN_HEIGHT - 10.0f), 0, ImVec2(0.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);
    ImGui::Begin("##hud_log", nullptr, kOverlay | ImGuiWindowFlags_AlwaysAutoResize);
    ComicNoir::WindowShadow();
    ImGui::PushFont(NULL, 17.0f);
    int shown = 0;
    for (int i = 0; i < DebugUI::LogCount() && shown < 4; i++)
    {
        const char* line = DebugUI::LogLine(i);
        if (strncmp(line, "[debug]", 7) == 0)
            continue;                           // debug-panel actions stay out of the game log
        const float alpha = std::max(0.25f, 1.0f - 0.22f * shown);
        ImGui::TextColored(ImVec4(0.92f, 0.87f, 0.81f, alpha), "%s", line);
        shown++;
    }
    if (shown == 0)
        ImGui::TextColored(kDim, "%s", Tr("Mine ore for materials. Defeat monsters to level up."));
    ImGui::PopFont();
    ImGui::End();

    // ---- town (C8): "Dungeon" label floating above the gate
    Camera* camera = Manager::GetGameObj<Camera>();
    if (map->IsTown() && camera)
    {
        const Vector3 gate = map->GetStairsPosition();
        const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
        const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(gate.x, 2.45f, gate.z, 1.0f), viewProj);
        const float cz = XMVectorGetZ(clip);
        if (cz >= 0.0f && cz <= 1.0f)
        {
            const float sx = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
            const float sy = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
            const char* label = Tr("Dungeon");
            const float size = 22.0f;
            const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, label);
            const ImVec2 pos(sx - ts.x * 0.5f, sy - ts.y * 0.5f);
            ImDrawList* draw = ImGui::GetBackgroundDrawList();
            draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 1.5f, pos.y + 1.5f), IM_COL32(0, 0, 0, 180), label);
            draw->AddText(ImGui::GetFont(), size, pos, IM_COL32(240, 200, 120, 255), label);
        }
    }

    // ---- the boss bar (floor 5): the witch's name and HP while she is awake, at the bottom centre
    // just above the weapon-skill button (14 + 44 px from the bottom), 40% of the screen wide (at
    // most 480 px) so it stays clear of the message log (bottom left) and key help (bottom right).
    if (Monsters* monsters = Manager::GetGameObj<Monsters>())
        if (const Monster* boss = monsters->GetBoss())
        {
            const float s = UiScale();
            const float h = 16.0f * s;
            const float w = std::min(480.0f * s, SCREEN_WIDTH * 0.4f);
            const float x0 = (SCREEN_WIDTH - w) * 0.5f;
            const float y0 = SCREEN_HEIGHT - (14.0f + 44.0f + 12.0f) * s - h;
            const float f = std::max(0.0f, std::min(1.0f, boss->hp / boss->maxHp));
            ImDrawList* draw = ImGui::GetBackgroundDrawList();
            const char* name = Tr(kMonster[(int)boss->type].name);
            const float nameSize = 22.0f * s;
            const ImVec2 ns = ImGui::GetFont()->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, name);
            const ImVec2 np(x0 + (w - ns.x) * 0.5f, y0 - ns.y - 4.0f * s);
            draw->AddText(ImGui::GetFont(), nameSize, ImVec2(np.x + 2.0f, np.y + 2.0f), IM_COL32(0, 0, 0, 200), name);
            draw->AddText(ImGui::GetFont(), nameSize, np, IM_COL32(240, 200, 120, 255), name);
            draw->AddRectFilled(ImVec2(x0 - 3.0f * s, y0 - 3.0f * s), ImVec2(x0 + w + 3.0f * s, y0 + h + 3.0f * s),
                IM_COL32(240, 240, 240, 255));                                  // white outline
            draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w, y0 + h), IM_COL32(13, 8, 8, 255));
            draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + w * f, y0 + h), ImGui::ColorConvertFloat4ToU32(kHpRed));
            char hp[32];
            snprintf(hp, sizeof(hp), "%d / %d", (int)ceilf(std::max(0.0f, boss->hp)), (int)boss->maxHp);
            const float hpSize = 14.0f * s;
            const ImVec2 hs = ImGui::GetFont()->CalcTextSizeA(hpSize, FLT_MAX, 0.0f, hp);
            draw->AddText(ImGui::GetFont(), hpSize, ImVec2(x0 + (w - hs.x) * 0.5f, y0 + (h - hs.y) * 0.5f),
                IM_COL32(255, 255, 255, 255), hp);
            DrawBossWarning(name);      // the intro banner, while it runs
        }

    // ---- C2: locked ore within 6 tiles shows the pickaxe it needs, in the ore's colour
    if (camera && !map->IsTown())
    {
        const Vector3 pp = player->GetPosition();
        const int px = (int)floorf(pp.x), pz = (int)floorf(pp.z);
        const XMMATRIX viewProj = camera->GetViewMatrix() * camera->GetProjectionMatrix();
        ImDrawList* draw = ImGui::GetBackgroundDrawList();
        const float size = 15.0f;
        for (int z = pz - 6; z <= pz + 6; z++)
            for (int x = px - 6; x <= px + 6; x++)
            {
                const int grade = map->GetOreGrade(x, z);
                if (grade < 0 || grade <= player->GetPickTier() || !map->IsVisible(x, z))
                    continue;
                const float dx = x + 0.5f - pp.x, dz = z + 0.5f - pp.z;
                if (dx * dx + dz * dz > 36.0f)
                    continue;
                const XMVECTOR clip = XMVector3TransformCoord(XMVectorSet(x + 0.5f, 1.0f, z + 0.5f, 1.0f), viewProj);
                const float cz = XMVectorGetZ(clip);
                if (cz < 0.0f || cz > 1.0f)
                    continue;
                const float sx = (XMVectorGetX(clip) + 1.0f) * 0.5f * SCREEN_WIDTH;
                const float sy = (1.0f - XMVectorGetY(clip)) * 0.5f * SCREEN_HEIGHT;
                const char* label = Tr(kPickTier[grade].name);
                const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, label);
                const ImVec2 pos(sx - ts.x * 0.5f, sy - ts.y * 0.5f);
                const OreDef& o = kOre[grade];
                draw->AddText(ImGui::GetFont(), size, ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 170), label);
                draw->AddText(ImGui::GetFont(), size, pos,
                    IM_COL32((int)(o.r * 255), (int)(o.g * 255), (int)(o.b * 255), 255), label);
            }
    }

    // ---- the Cave Map (crafted upgrade): the explored floor in the top-right corner, under the
    // Options button. Dungeon floors only. North (+z, away from the camera) is up. Styled after
    // the floor's theme: grey stone in the cave, moss, tree tops and fireflies in the dark forest.
    if (!map->IsTown() && player->GetUpgradeCount(UpgradeId::CaveMap) > 0)
    {
        struct MapTheme
        {
            ImU32 bg, frameOuter, frameInner, title;
            ImU32 floorSeen, floorLit, wall, wallEdge, block;
            ImU32 stairs, stairsEdge, outline;
        };
        static const MapTheme kCaveTheme =
        {
            IM_COL32(22, 20, 24, 205),   IM_COL32(126, 118, 108, 255), IM_COL32(34, 32, 36, 255), IM_COL32(225, 208, 170, 255),
            IM_COL32(110, 98, 80, 190),  IM_COL32(168, 150, 118, 225), IM_COL32(50, 52, 60, 230), IM_COL32(98, 100, 112, 245),
            IM_COL32(128, 122, 116, 235),
            IM_COL32(120, 230, 140, 255), IM_COL32(20, 40, 24, 255),   IM_COL32(30, 24, 18, 255),
        };
        static const MapTheme kForestTheme =
        {
            IM_COL32(10, 16, 18, 210),   IM_COL32(74, 116, 72, 255),   IM_COL32(64, 44, 96, 255),  IM_COL32(194, 232, 172, 255),
            IM_COL32(38, 66, 44, 190),   IM_COL32(70, 118, 72, 225),   IM_COL32(14, 28, 20, 230),  IM_COL32(34, 80, 46, 245),
            IM_COL32(118, 116, 108, 235),
            IM_COL32(250, 220, 120, 255), IM_COL32(48, 34, 8, 255),    IM_COL32(8, 14, 10, 255),
        };
        const bool forest = map->IsForest();
        const MapTheme& th = forest ? kForestTheme : kCaveTheme;

        const float s = UiScale();
        const float ts = 5.0f * s;                          // one tile, in pixels
        const float pad = 6.0f * s;
        const float titleH = 18.0f * s;
        const ImVec2 size(TileMap::W * ts + pad * 2.0f, TileMap::H * ts + pad * 2.0f + titleH);
        // just under the Options button: it sits at y 10, its font (13) grows with the UI scale,
        // its padding (window 8 + frame 3, top and bottom) does not; then a 6 px gap
        const float mapTop = 10.0f + 13.0f * s + (8.0f + 3.0f) * 2.0f + 6.0f;
        ImGui::SetNextWindowPos(ImVec2(SCREEN_WIDTH - 10.0f, mapTop), 0, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowSize(size);
        ImGui::Begin("##hud_map", nullptr, kOverlay | ImGuiWindowFlags_NoBackground);
        ComicNoir::WindowShadow();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float t = (float)ImGui::GetTime();

        // the frame: background, an outer rim and an inner line (stone bevel / moss with violet night)
        const ImVec2 w1(wp.x + size.x, wp.y + size.y);
        draw->AddRectFilled(wp, w1, th.bg, 6.0f * s);
        draw->AddRect(wp, w1, th.frameOuter, 6.0f * s, 0, 2.0f * s);
        draw->AddRect(ImVec2(wp.x + 3.0f * s, wp.y + 3.0f * s), ImVec2(w1.x - 3.0f * s, w1.y - 3.0f * s), th.frameInner, 4.0f * s, 0, 1.0f);

        // the title row: the floor, as the status panel names it
        {
            char title[48];
            snprintf(title, sizeof(title), Tr("Floor %d"), map->GetFloor());
            draw->AddText(ImGui::GetFont(), 15.0f * s, ImVec2(wp.x + pad + 2.0f * s, wp.y + pad - 1.0f * s), th.title, title);
            draw->AddLine(ImVec2(wp.x + pad, wp.y + pad + titleH - 3.0f * s), ImVec2(w1.x - pad, wp.y + pad + titleH - 3.0f * s),
                          th.frameOuter, 1.0f);
        }

        const float left = wp.x + pad, top = wp.y + pad + titleH;
        auto toScreen = [&](float x, float z) { return ImVec2(left + x * ts, top + (TileMap::H - z) * ts); };
        auto open = [&](int x, int z) { const Tile k = map->Get(x, z); return k != Tile::Wall; };

        for (int z = 0; z < TileMap::H; z++)
            for (int x = 0; x < TileMap::W; x++)
            {
                if (!map->IsSeen(x, z))
                    continue;
                const ImVec2 a = toScreen((float)x, (float)(z + 1));
                const ImVec2 b(a.x + ts, a.y + ts);
                const Tile k = map->Get(x, z);
                if (k == Tile::Wall)
                {
                    const bool edge = open(x - 1, z) || open(x + 1, z) || open(x, z - 1) || open(x, z + 1);
                    if (!forest)
                    {
                        draw->AddRectFilled(a, b, edge ? th.wallEdge : th.wall);    // the cave's outline reads lighter
                        continue;
                    }
                    // the forest: dark ground under the trees, a round tree top on the edge ones
                    draw->AddRectFilled(a, b, th.wall);
                    if (edge)
                    {
                        const unsigned h = (unsigned)(x * 73856093) ^ (unsigned)(z * 19349663);
                        const float shade = 0.85f + 0.15f * (float)(h % 3) / 2.0f;
                        const ImU32 top3 = IM_COL32((int)(34 * shade), (int)(80 * shade), (int)(46 * shade), 245);
                        draw->AddCircleFilled(ImVec2(a.x + ts * 0.5f, a.y + ts * 0.5f), ts * 0.68f, top3, 10);
                    }
                    continue;
                }
                if (k == Tile::Stairs)
                    continue;                               // drawn on top below
                ImU32 col = map->IsVisible(x, z) ? th.floorLit : th.floorSeen;
                if (k == Tile::Block)
                {
                    const int grade = map->GetOreGrade(x, z);
                    if (grade >= 0)
                    {
                        const unsigned int rgb = OreRgb(grade);
                        col = IM_COL32((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, 240);
                    }
                    else
                        col = th.block;
                }
                draw->AddRectFilled(a, b, col);
            }

        // the forest's fireflies: a few pale dots blinking over explored ground, each drifting to a
        // new spot every few seconds
        if (forest)
            for (int k = 0; k < 12; k++)
            {
                const float phase = t * 0.3f + k * 0.618f;
                const int cycle = (int)floorf(phase);
                const float frac = phase - cycle;
                const unsigned h = (unsigned)(k * 2654435761u) ^ (unsigned)(cycle * 40503u + 977u);
                const int fx = (int)(h % TileMap::W), fz = (int)((h / TileMap::W) % TileMap::H);
                if (!map->IsSeen(fx, fz) || map->Get(fx, fz) != Tile::Floor)
                    continue;
                const float alpha = sinf(frac * XM_PI);
                const ImVec2 c = toScreen(fx + 0.5f + 0.4f * sinf(t * 0.9f + k), fz + 0.5f + 0.4f * cosf(t * 0.7f + k));
                draw->AddCircleFilled(c, ts * 0.9f, IM_COL32(220, 240, 140, (int)(50 * alpha)));
                draw->AddCircleFilled(c, ts * 0.35f, IM_COL32(240, 250, 170, (int)(230 * alpha)));
            }

        // the stairs, once seen: a bright square with a slow pulse
        const Vector3 st = map->GetStairsPosition();
        if (map->StairsOpen() && map->IsSeen((int)floorf(st.x), (int)floorf(st.z)))
        {
            const ImVec2 c = toScreen(st.x, st.z);
            const float pulse = 0.5f + 0.5f * sinf(t * 4.0f);
            const float r = ts * (0.8f + 0.3f * pulse);
            draw->AddRectFilled(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), th.stairs);
            draw->AddRect(ImVec2(c.x - r - 1.0f, c.y - r - 1.0f), ImVec2(c.x + r + 1.0f, c.y + r + 1.0f), th.stairsEdge);
        }

        // monsters in sight right now: red dots
        if (const Monsters* monsters = Manager::GetGameObj<Monsters>())
            for (const Monster& m : monsters->GetList())
            {
                if (m.hp <= 0.0f || !map->IsVisible((int)floorf(m.x), (int)floorf(m.z)))
                    continue;
                const ImVec2 c = toScreen(m.x, m.z);
                draw->AddCircleFilled(c, ts * 0.75f, th.outline);
                draw->AddCircleFilled(c, ts * 0.55f, IM_COL32(235, 60, 50, 255));
            }

        // the player: a gold arrow pointing the way they face
        {
            const Vector3 pp = player->GetPosition();
            const Vector3 f = player->GetFacing();
            float fx = f.x, fz = f.z;
            const float fl = sqrtf(fx * fx + fz * fz);
            if (fl > 1e-4f) { fx /= fl; fz /= fl; } else { fx = 0.0f; fz = 1.0f; }
            const ImVec2 c = toScreen(pp.x, pp.z);
            const ImVec2 dir(fx, -fz);                      // screen y grows downward
            const ImVec2 side(-dir.y, dir.x);
            const float len = ts * 1.5f, wid = ts * 0.9f;
            const ImVec2 tip(c.x + dir.x * len, c.y + dir.y * len);
            const ImVec2 l(c.x - dir.x * len * 0.6f + side.x * wid, c.y - dir.y * len * 0.6f + side.y * wid);
            const ImVec2 r(c.x - dir.x * len * 0.6f - side.x * wid, c.y - dir.y * len * 0.6f - side.y * wid);
            draw->AddTriangleFilled(tip, l, r, IM_COL32(255, 211, 107, 255));
            draw->AddTriangle(tip, l, r, th.outline, 1.0f);
        }
        ImGui::End();
    }

    // ---- bottom-right key help
    ImGui::SetNextWindowPos(ImVec2(SCREEN_WIDTH - 10.0f, SCREEN_HEIGHT - 10.0f), 0, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.35f);
    ImGui::Begin("##hud_keys", nullptr, kOverlay | ImGuiWindowFlags_AlwaysAutoResize);
    ComicNoir::WindowShadow();
    ImGui::PushFont(NULL, 15.0f);
    if (Input::UsingPad() && Input::PlayStationStyle())     // a DualSense: PlayStation symbols
    {
        ImGui::TextColored(kDim, "%s", Tr("L stick move   R stick aim   R2 / \xE2\x96\xA1 attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", Tr("L2 / \xC3\x97 skill   R1 / \xE2\x96\xB3 weapon skill   L1 bomb"));
        ImGui::TextColored(kDim, "%s", Tr("D-pad up potion   D-pad down torch   Create craft   Options options"));
    }
    else if (Input::UsingPad())     // the last input came from the controller: its buttons
    {
        ImGui::TextColored(kDim, "%s", Tr("L stick move   R stick aim   RT / X attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", Tr("LT / A skill   RB / Y weapon skill   LB bomb"));
        ImGui::TextColored(kDim, "%s", Tr("D-pad up potion   D-pad down torch   View craft   Menu options"));
    }
    else
    {
        ImGui::TextColored(kDim, "%s", Tr("WASD move   Mouse aim   J / Space / Left click attack & mine (hold)"));
        ImGui::TextColored(kDim, "%s", Tr("K / Shift / Right click skill   Z / Middle click weapon skill"));
        ImGui::TextColored(kDim, "%s", TutorialRun() ? Tr("Q potion   C craft   E bomb   F torch   Esc options   F1 debug") :
            Tr("Q potion   C craft   E bomb   F torch   R restart   Esc options   F1 debug"));
    }
    ImGui::PopFont();
    ImGui::End();
}
