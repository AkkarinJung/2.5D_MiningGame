// Title.cpp - the title screen: the 3D dungeon scene (TitleStage) plus the logo, the menu
// (Start / Exit) and the fades, drawn over it with ImGui's draw list.
//
// The logo is drawn in code too: each letter of DEEPVEIN is a 5 x 7 grid of gold blocks (with a
// few glowing rune stones) that drop into place one after another, with a shine sweeping across. Everything is
// alpha blended over the 3D scene, and the whole loop (logo included) replays every
// TitleStage::kLoopTime seconds.

#include "main.h"
#include "FrameRate.h"
#include "manager.h"
#include "renderer.h"
#include "input.h"
#include "Title.h"
#include "TitleStage.h"
#include "Loading.h"
#include "ClassSelect.h"
#include "OptionsMenu.h"
#include "GameState.h"
#include "TownDecor.h"
#include "Text.h"
#include "imgui/imgui.h"
#include <cmath>
#include <cfloat>
#include <algorithm>

namespace
{
	// DEEPVEIN as 5 x 7 block letters ('#' = a block)
	const char* const kGlyphD[7] = { "####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####." };
	const char* const kGlyphE[7] = { "#####", "#....", "#....", "####.", "#....", "#....", "#####" };
	const char* const kGlyphP[7] = { "####.", "#...#", "#...#", "####.", "#....", "#....", "#...." };
	const char* const kGlyphV[7] = { "#...#", "#...#", "#...#", "#...#", ".#.#.", ".#.#.", "..#.." };
	const char* const kGlyphI[7] = { "#####", "..#..", "..#..", "..#..", "..#..", "..#..", "#####" };
	const char* const kGlyphN[7] = { "#...#", "##..#", "#.#.#", "#.#.#", "#.#.#", "#..##", "#...#" };
	const char* const* const kLogo[8] = { kGlyphD, kGlyphE, kGlyphE, kGlyphP, kGlyphV, kGlyphE, kGlyphI, kGlyphN };

	const float kLogoStart = 0.9f;      // seconds into the loop when the first block drops
	const float kFadeIn = 1.2f;
	const float kFadeOut = 1.5f;
	const float kLeaveFade = 0.45f;		// after a menu choice: fade to black, then act

	unsigned Hash(int a, int b)
	{
		unsigned h = (unsigned)a * 374761393u + (unsigned)b * 668265263u;
		h = (h ^ (h >> 13)) * 1274126177u;
		return h ^ (h >> 16);
	}

	ImU32 Rgba(float r, float g, float b, float a)
	{
		auto c = [](float x) { return (int)(std::max(0.0f, std::min(1.0f, x)) * 255.0f + 0.5f); };
		return IM_COL32(c(r), c(g), c(b), c(a));
	}

	// Ease-out with a little overshoot: the block lands and settles
	float EaseOutBack(float t)
	{
		t = std::max(0.0f, std::min(1.0f, t));
		const float c = 1.7f;
		const float u = t - 1.0f;
		return 1.0f + (c + 1.0f) * u * u * u + c * u * u;
	}

	// Text with a dark outline (8 offsets), centred on x
	void OutlinedText(ImDrawList* draw, float size, float cx, float y, ImU32 color, ImU32 outline, const char* text)
	{
		ImFont* font = ImGui::GetFont();
		const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
		const ImVec2 pos(floorf(cx - extent.x * 0.5f), floorf(y));
		const float o = std::max(1.0f, size / 14.0f);
		for (int k = 0; k < 8; k++)
		{
			const float a = k * 3.14159265f / 4.0f;
			draw->AddText(font, size, ImVec2(pos.x + cosf(a) * o, pos.y + sinf(a) * o), outline, text);
		}
		draw->AddText(font, size, pos, color, text);
	}

	// A four-pointed twinkle
	void Twinkle(ImDrawList* draw, float x, float y, float r, ImU32 color)
	{
		draw->AddQuadFilled(ImVec2(x, y - r), ImVec2(x + r * 0.22f, y), ImVec2(x, y + r), ImVec2(x - r * 0.22f, y), color);
		draw->AddQuadFilled(ImVec2(x - r, y), ImVec2(x, y - r * 0.22f), ImVec2(x + r, y), ImVec2(x, y + r * 0.22f), color);
	}
}

void Title::Init()
{
	FrameRate::SetSceneCap(60);		// a menu: 60 frames a second is plenty
	m_Leaving = false;
	m_Choice = kStart;
	m_Chosen = -1;
	m_LeaveTime = 0.0f;
	m_MenuFade = 0.0f;
	m_MenuShown = false;
	LoadAssets();					// the first scene: no loading screen, the models load here
	m_Options = Manager::AddGameObj<OptionsMenu>();		// first: its Init applies the saved options,
	m_Options->SetTitleMode(true);						// then the stage sets its own look on top
	m_OptionsWasOpen = false;
	m_Stage = Manager::AddGameObj<TitleStage>();
	TownDecor::PreloadModels();		// nature models load in the background while the title is up
}

// The hero and dungeon models, before the stage is made (from Init)
void Title::LoadAssets()
{
	TitleStage::LoadAssets();
}

void Title::Uninit()
{
	m_Stage = nullptr;				// the Manager deletes the stage and the options with the other objects
	m_Options = nullptr;
}

void Title::Update()
{
	UpdateMenu();
	if (m_Stage)
	{
		// the mouse belongs to the scene (drag the springs and the cloth) unless it is over the
		// menu, Options is open or the title is on its way out
		const float mx = (float)Input::GetMouseX(), my = (float)Input::GetMouseY();
		const bool overMenu = m_MenuShown && fabsf(mx - SCREEN_WIDTH * 0.5f) < m_PlateHalfWidth && my >= m_PlateTop && my <= m_PlateBottom;
		m_Stage->SetMouseBlocked(overMenu, OptionsOpen() || m_Chosen >= 0);
	}
	DrawOverlay();
}

// The menu: Up / Down (or W / S) move the highlight, Enter / Space pick it; the mouse highlights
// the item under it and a left click picks it. A key pressed before the menu has appeared just
// brings it up. After a pick the screen fades to black, then the game starts or the window closes.
void Title::UpdateMenu()
{
	if (!m_Stage)
		return;
	const float dt = 1.0f / 60.0f;

	// while Options is open it has the keys and the mouse (and the frame it closes on, so its
	// closing Esc does not also move the highlight)
	const bool optionsOpen = OptionsOpen();
	const bool skip = optionsOpen || m_OptionsWasOpen;
	m_OptionsWasOpen = optionsOpen;
	if (skip)
		return;

	if (m_Chosen >= 0)
	{
		m_LeaveTime += dt;
		if (m_LeaveTime >= kLeaveFade && !m_Leaving)
		{
			m_Leaving = true;
			if (m_Chosen == kStart)
				Loading::Go(new ClassSelect(), ClassSelect::LoadAssets);			// every scene change shows the loading screen
			else
				PostMessage(GetWindow(), WM_CLOSE, 0, 0);	// closes the window, which ends the game
		}
		return;
	}

	const bool confirm = Input::GetKeyTrigger(VK_RETURN) || Input::GetKeyTrigger(VK_SPACE);
	const bool up = Input::GetKeyTrigger(VK_UP) || Input::GetKeyTrigger('W');
	const bool down = Input::GetKeyTrigger(VK_DOWN) || Input::GetKeyTrigger('S');
	const bool click = Input::GetKeyTrigger(VK_LBUTTON);

	if (!m_MenuShown)
	{
		// it appears with the subtitle; any key or click brings it up at once
		if (m_Stage->LoopTime() > kLogoStart + 2.0f || confirm || up || down || click)
			m_MenuShown = true;
		return;
	}
	m_MenuFade = std::min(1.0f, m_MenuFade + dt / 0.4f);

	if (up)
		m_Choice = (m_Choice + kMenuCount - 1) % kMenuCount;
	if (down)
		m_Choice = (m_Choice + 1) % kMenuCount;
	if (Input::GetKeyTrigger(VK_ESCAPE))
		m_Choice = kExit;

	// the mouse: the item under the cursor
	int hover = -1;
	if (Input::MouseInside())
	{
		const float mx = (float)Input::GetMouseX(), my = (float)Input::GetMouseY();
		for (int k = 0; k < kMenuCount; k++)
			if (fabsf(mx - SCREEN_WIDTH * 0.5f) < m_ItemHalfWidth && my >= m_ItemTop[k] && my <= m_ItemBottom[k])
				hover = k;
		if (hover >= 0 && Input::MouseMoved())
			m_Choice = hover;
	}

	if (confirm || (click && hover >= 0))
	{
		if (click && hover >= 0)
			m_Choice = hover;
		if (m_Choice == kOptions)
		{
			if (m_Options)
				m_Options->Show();			// the window opens over the title; the scene keeps playing
			return;
		}
		m_Chosen = m_Choice;
		m_LeaveTime = 0.0f;
	}
}

void Title::Draw()
{
}

void Title::DrawOverlay()
{
	if (!m_Stage)
		return;
	ImDrawList* draw = ImGui::GetBackgroundDrawList();
	const float W = (float)SCREEN_WIDTH, H = (float)SCREEN_HEIGHT;
	const float t = m_Stage->LoopTime();
	const float clock = m_Stage->Clock();

	// ---- the logo: 8 letters x 5 columns, one block gap between letters
	const int columns = 8 * 6 - 1;
	const float block = floorf(std::min(W * 0.56f / columns, H * 0.12f / 7.0f));
	const float logoW = block * columns;
	const float left = floorf((W - logoW) * 0.5f), top = floorf(H * 0.06f);
	const float logoFade = std::min(1.0f, std::max(0.0f, (t - kLogoStart) / 0.3f));

	// the shine: a bright diagonal band sweeping across twice a loop
	const float sweepA = (t - 4.0f) / 1.1f, sweepB = (t - 15.0f) / 1.1f;
	const float sweep = (sweepA > 0.0f && sweepA < 1.0f) ? sweepA : (sweepB > 0.0f && sweepB < 1.0f) ? sweepB : -1.0f;

	// a soft dark plate behind the logo, so it reads over any part of the scene
	if (logoFade > 0.0f)
		draw->AddRectFilled(ImVec2(left - block * 1.5f, top - block * 1.2f), ImVec2(left + logoW + block * 1.5f, top + block * 8.6f),
			Rgba(0.05f, 0.03f, 0.08f, 0.28f * logoFade), block * 1.5f);

	for (int pass = 0; pass < 2; pass++)		// 0: drop shadows, 1: the blocks
		for (int letter = 0; letter < 8; letter++)
			for (int row = 0; row < 7; row++)
				for (int col = 0; col < 5; col++)
				{
					if (kLogo[letter][row][col] != '#')
						continue;
					// each block drops in: letter by letter, bottom rows first
					const float start = kLogoStart + letter * 0.12f + (6 - row) * 0.035f + col * 0.012f;
					const float k = (t - start) / 0.38f;
					if (k <= 0.0f)
						continue;
					const float drop = (1.0f - EaseOutBack(k)) * block * 4.0f;
					const float alpha = std::min(1.0f, k * 3.0f);
					const float x = left + (letter * 6 + col) * block;
					const float y = top + row * block - drop;
					const float s = block - 2.0f;

					if (pass == 0)
					{
						draw->AddRectFilled(ImVec2(x + block * 0.3f, y + block * 0.35f), ImVec2(x + block * 0.3f + s, y + block * 0.35f + s),
							Rgba(0.0f, 0.0f, 0.0f, 0.35f * alpha), 2.0f);
						continue;
					}
					// mostly gold; now and then a glowing rune stone or a gem
					const unsigned h = Hash(letter * 8 + row, col);
					// deep gold, with now and then a vivid gem block
					float r = 1.0f, g = 0.66f + 0.14f * ((h & 0xff) / 255.0f), b = 0.1f;
					switch ((h >> 8) % 17)
					{
					case 0: r = 0.12f; g = 0.82f; b = 1.0f; break;     // rune stone
					case 1: r = 1.0f; g = 0.1f; b = 0.25f; break;      // ruby
					case 2: r = 0.12f; g = 1.0f; b = 0.4f; break;      // emerald
					case 3: r = 0.72f; g = 0.25f; b = 1.0f; break;     // amethyst
					default: break;
					}
					// the shine band brightens the blocks it passes
					float shine = 0.0f;
					if (sweep >= 0.0f)
					{
						const float u = (x - left + (top + 7 * block - y) * 0.6f) / (logoW + 7 * block * 0.6f);
						shine = std::max(0.0f, 1.0f - fabsf(u - sweep) * 9.0f);
					}
					r += (1.0f - r) * shine;
					g += (1.0f - g) * shine;
					b += (1.0f - b) * shine;

					const ImVec2 p0(x, y), p1(x + s, y + s);
					const float bevel = std::max(2.0f, block * 0.18f);
					draw->AddRectFilled(ImVec2(p0.x - 2.0f, p0.y - 2.0f), ImVec2(p1.x + 2.0f, p1.y + 2.0f), Rgba(0.2f, 0.1f, 0.04f, alpha), 3.0f);   // outline
					draw->AddRectFilled(p0, p1, Rgba(r, g, b, alpha), 2.0f);                                                                  // face
					draw->AddRectFilled(p0, ImVec2(p1.x, p0.y + bevel), Rgba(r + 0.3f, g + 0.3f, b + 0.3f, alpha));                           // lit top
					draw->AddRectFilled(ImVec2(p0.x, p1.y - bevel), p1, Rgba(r * 0.62f, g * 0.55f, b * 0.5f, alpha));                         // shaded bottom
					draw->AddRectFilled(ImVec2(p1.x - bevel, p0.y + bevel), ImVec2(p1.x, p1.y - bevel), Rgba(r * 0.8f, g * 0.72f, b * 0.65f, alpha));
				}

	// twinkles over the finished logo
	if (t > kLogoStart + 1.6f)
		for (int k = 0; k < 6; k++)
		{
			const float period = 1.7f + 0.3f * k;
			const float phase = fmodf(clock + k * 0.77f, period) / period;
			if (phase > 0.25f)
				continue;
			const unsigned h = Hash(k, (int)((clock + k * 0.77f) / period));
			const float x = left + (h % 1000) / 1000.0f * logoW, y = top + ((h >> 10) % 1000) / 1000.0f * block * 7.0f;
			const float grow = sinf(phase / 0.25f * 3.14159265f);
			Twinkle(draw, x, y, block * 1.1f * grow, Rgba(1.0f, 1.0f, 0.9f, 0.9f * grow * logoFade));
		}

	// ---- subtitle and prompt
	const float subFade = std::min(1.0f, std::max(0.0f, (t - (kLogoStart + 1.4f)) / 0.6f));
	if (subFade > 0.0f)
		OutlinedText(draw, std::max(18.0f, block * 1.5f), W * 0.5f, top + block * 7.9f,
			Rgba(1.0f, 0.95f, 0.85f, subFade), Rgba(0.1f, 0.05f, 0.02f, subFade * 0.9f), Tr("Descend. Fight. Claim the treasure."));
	// ---- fades: in at the start of every loop, out at its end (the reset happens in the dark)
	float black = 0.0f;
	if (t < kFadeIn)
		black = 1.0f - t / kFadeIn;
	if (t > TitleStage::kLoopTime - kFadeOut)
		black = (t - (TitleStage::kLoopTime - kFadeOut)) / kFadeOut;
	if (black > 0.0f)
		draw->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(W, H), Rgba(0.0f, 0.0f, 0.0f, std::min(1.0f, black)));

	// the menu stays readable through the loop's fades
	DrawMenu(draw, block);
	DrawGrabHint(draw);

	// after a pick: everything fades to black
	if (m_Chosen >= 0)
		draw->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(W, H), Rgba(0.0f, 0.0f, 0.0f, std::min(1.0f, m_LeaveTime / kLeaveFade)));
}

// Start / Exit near the bottom: the highlighted one is gold, larger, with gems either side
// that pulse; the other is a dim white. A dark plate behind keeps them readable.
void Title::DrawMenu(ImDrawList* draw, float block)
{
	const float W = (float)SCREEN_WIDTH, H = (float)SCREEN_HEIGHT;
	const char* labels[kMenuCount] = { Tr("Start"), Tr("Options"), Tr("Exit") };
	static const char* const kIcons[kMenuCount] = { "play", "settings", "exit" };
	const float size = std::max(22.0f, block * 1.9f);
	const float gap = size * 1.45f;
	const float firstY = H * 0.68f;
	ImFont* font = ImGui::GetFont();

	float widest = 0.0f;
	for (int k = 0; k < kMenuCount; k++)
		widest = std::max(widest, font->CalcTextSizeA(size * 1.15f, FLT_MAX, 0.0f, labels[k]).x);
	m_ItemHalfWidth = widest * 0.5f + size * 2.4f;		// room for the icon and the gems
	for (int k = 0; k < kMenuCount; k++)
	{
		m_ItemTop[k] = firstY + gap * k - size * 0.2f;
		m_ItemBottom[k] = m_ItemTop[k] + size * 1.3f;
	}

	m_PlateHalfWidth = m_ItemHalfWidth + size * 0.4f;
	m_PlateTop = m_ItemTop[0] - size * 0.35f;
	m_PlateBottom = m_ItemBottom[kMenuCount - 1] + size * 0.35f;

	const float a = m_MenuFade * (OptionsOpen() ? 0.25f : 1.0f);	// dimmed under the options window
	if (a <= 0.0f)
		return;
	const float clock = m_Stage->Clock();
	draw->AddRectFilled(ImVec2(W * 0.5f - m_PlateHalfWidth, m_PlateTop), ImVec2(W * 0.5f + m_PlateHalfWidth, m_PlateBottom),
		Rgba(0.05f, 0.03f, 0.08f, 0.45f * a), size * 0.5f);

	for (int k = 0; k < kMenuCount; k++)
	{
		const bool on = k == m_Choice;
		const bool picked = k == m_Chosen;
		const float pulse = 0.5f + 0.5f * sinf(clock * (picked ? 18.0f : 4.0f));
		const float s = on ? size * 1.15f : size;
		const float y = firstY + gap * k + (size - s) * 0.5f;
		const float half = font->CalcTextSizeA(s, FLT_MAX, 0.0f, labels[k]).x * 0.5f;
		{
			// the item's Deepvein icon left of the word
			const float ic = s * 1.25f, cx = W * 0.5f - half - s * 0.75f, cy = y + s * 0.55f;
			UiTheme::GameIcon(draw, kIcons[k], cx - ic * 0.5f, cy - ic * 0.5f, cx + ic * 0.5f, cy + ic * 0.5f, on ? a : 0.85f * a);
		}
		if (on)
		{
			OutlinedText(draw, s, W * 0.5f, y, Rgba(1.0f, 0.82f + 0.15f * pulse, 0.3f + 0.3f * pulse, a), Rgba(0.2f, 0.08f, 0.02f, 0.95f * a), labels[k]);
			// a gem either side (past the icon), bobbing in toward the word
			const float cy = y + s * 0.55f, r = s * 0.22f;
			const float off = half + s * 1.65f + s * 0.12f * pulse;
			for (int side = -1; side <= 1; side += 2)
			{
				const float cx = W * 0.5f + side * off;
				draw->AddQuadFilled(ImVec2(cx, cy - r), ImVec2(cx + r * 0.75f, cy), ImVec2(cx, cy + r), ImVec2(cx - r * 0.75f, cy),
					Rgba(0.35f, 0.9f, 1.0f, a));
				draw->AddQuadFilled(ImVec2(cx, cy - r), ImVec2(cx + r * 0.75f, cy), ImVec2(cx, cy), ImVec2(cx - r * 0.75f, cy),
					Rgba(0.75f, 1.0f, 1.0f, a));
			}
		}
		else
			OutlinedText(draw, s, W * 0.5f, y, Rgba(0.82f, 0.8f, 0.78f, 0.85f * a), Rgba(0.1f, 0.05f, 0.02f, 0.8f * a), labels[k]);
	}

	// how to pick
	{
		// as key and button icons on a dark strip, centred under the menu
		const char* spec = UiTheme::PickIcons("[arrows] {Choose}  [Enter] {Confirm}", "pDpad {Choose}  pA {Confirm}");
		const float h = std::max(14.0f, size * 0.5f) / 0.68f, w = UiTheme::IconsWidth(spec, h);
		const float x = W * 0.5f - w * 0.5f, y = m_ItemBottom[kMenuCount - 1] + size * 0.5f;
		draw->AddRectFilled(ImVec2(x - 10.0f, y - 4.0f), ImVec2(x + w + 10.0f, y + h + 4.0f), Rgba(0.0f, 0.0f, 0.0f, 0.4f * a), 8.0f);
		UiTheme::DrawIcons(draw, x, y, spec, h, 0xd9d1bf, 0.85f * a);
	}
}

// What the mouse can do in the scene: a ring on the point a click would grab (filled while
// dragging, with the grab cursor), and once the menu is up, a hint line at the bottom
void Title::DrawGrabHint(ImDrawList* draw)
{
	if (!m_Stage || OptionsOpen() || m_Chosen >= 0)
		return;
	const float W = (float)SCREEN_WIDTH, H = (float)SCREEN_HEIGHT;
	const float clock = m_Stage->Clock();
	float x, y;
	bool dragging;
	if (m_Stage->GrabHint(x, y, dragging))
	{
		const float r = 11.0f + (dragging ? 0.0f : 2.5f * sinf(clock * 7.0f));
		if (dragging)
			draw->AddCircleFilled(ImVec2(x, y), r * 0.55f, Rgba(1.0f, 0.85f, 0.35f, 0.75f));
		draw->AddCircle(ImVec2(x, y), r + 1.5f, Rgba(0.1f, 0.05f, 0.02f, 0.7f), 24, 4.0f);
		draw->AddCircle(ImVec2(x, y), r, Rgba(1.0f, 0.88f, 0.4f, 0.95f), 24, 2.0f);
		ImGui::SetMouseCursor(dragging ? ImGuiMouseCursor_ResizeAll : ImGuiMouseCursor_Hand);
	}
	if (m_MenuFade > 0.0f)
		OutlinedText(draw, 15.0f, W * 0.5f, H - 28.0f, Rgba(0.9f, 0.86f, 0.78f, 0.75f * m_MenuFade), Rgba(0.05f, 0.03f, 0.02f, 0.7f * m_MenuFade),
			Tr("Mouse: drag the banners, the lantern or the spider. Click the water."));
}
