#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Camera.h"
#include "input.h"
#include "Title.h"
#include "Game.h"
#include "audio.h"
#include "DebugUI.h"
#include "GpuStats.h"
#include "SaveData.h"
#include "Text.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include "ModelCache.h"
#include "VFX.h"
#include "modelRenderer.h"
#include "Sfx.h"
#include "PostFX.h"
#include "Player.h"

#include "GameObject.h"
#include "imgui/imgui.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <string>
#include <typeinfo>
#include <vector>

std::list<GameObject*> Manager::m_GameObjects;
Scene* Manager::m_Scene = nullptr;
Scene* Manager::m_NextScene = nullptr;
float Manager::m_ChangeTime = 0.0f;
float Manager::m_RenderAlpha = 1.0f;

// ---- F1 profiler: CPU milliseconds per object and per frame section, averaged over half a
// second. GPU work shows up as "Present" (Renderer::End waits there when the GPU is behind).
namespace
{
	struct ProfAcc { double update = 0.0, shadow = 0.0, draw = 0.0; };
	enum { SecShadows, SecPostFX, SecDebugUI, SecPresent, SecUpdateAll, SecCount };
	const char* const kSecName[SecCount] = { "Shadow passes (all)", "Post FX", "Debug UI", "Present (GPU wait)", "Updates (all)" };
	std::map<std::string, ProfAcc> g_ProfAcc, g_ProfShown;
	double g_Sec[SecCount] = {}, g_SecShown[SecCount] = {};
	int g_ProfFrames = 0, g_ProfUpdates = 0, g_FramesShown = 1, g_UpdatesShown = 0;
	double g_ProfStart = 0.0, g_FrameMsShown = 0.0;
	bool g_ProfOn = true;

	double ProfNow()
	{
		LARGE_INTEGER f, c;
		QueryPerformanceFrequency(&f);
		QueryPerformanceCounter(&c);
		return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;     // ms
	}
	std::string ProfName(GameObject* obj)
	{
		const char* n = typeid(*obj).name();
		if (strncmp(n, "class ", 6) == 0)
			n += 6;
		return n;
	}
	// Time one call into the slot; nothing when the profiler is off
	template<class F> void Prof(GameObject* obj, double ProfAcc::* slot, F call)
	{
		if (!g_ProfOn) { call(); return; }
		const double a = ProfNow();
		call();
		g_ProfAcc[ProfName(obj)].*slot += ProfNow() - a;
	}
	template<class F> void ProfSec(int sec, F call)
	{
		if (!g_ProfOn) { call(); return; }
		const double a = ProfNow();
		call();
		g_Sec[sec] += ProfNow() - a;
	}
	void ProfFrameEnd()
	{
		if (!g_ProfOn)
			return;
		g_ProfFrames++;
		const double now = ProfNow();
		if (g_ProfStart == 0.0)
			g_ProfStart = now;
		if (now - g_ProfStart < 500.0)
			return;
		g_ProfShown = g_ProfAcc;
		for (int i = 0; i < SecCount; i++)
			g_SecShown[i] = g_Sec[i];
		g_FramesShown = std::max(1, g_ProfFrames);
		g_UpdatesShown = g_ProfUpdates;
		g_FrameMsShown = (now - g_ProfStart) / g_FramesShown;
		g_ProfAcc.clear();
		for (double& s : g_Sec)
			s = 0.0;
		g_ProfFrames = g_ProfUpdates = 0;
		g_ProfStart = now;
	}
}

bool Manager::ProfilerOn() { return g_ProfOn; }
double Manager::ProfilerNow() { return ProfNow(); }
void Manager::ProfilerAdd(const char* name, int column, double ms)
{
	if (!g_ProfOn)
		return;
	ProfAcc& acc = g_ProfAcc[name];
	(column == 0 ? acc.update : column == 1 ? acc.shadow : acc.draw) += ms;
}

void Manager::DrawProfilerUI()
{
	ImGui::Checkbox("Measure", &g_ProfOn);
	const double frames = (double)g_FramesShown;
	ImGui::Text("Frame %.2f ms (%.0f FPS), %.2f updates per frame", g_FrameMsShown,
		g_FrameMsShown > 0.0 ? 1000.0 / g_FrameMsShown : 0.0, g_UpdatesShown / frames);
	for (int i = 0; i < SecCount; i++)
		ImGui::Text("  %-20s %6.2f ms", kSecName[i], g_SecShown[i] / frames);
	// objects, the most expensive first (ms per drawn frame)
	std::vector<std::pair<std::string, ProfAcc>> rows(g_ProfShown.begin(), g_ProfShown.end());
	std::sort(rows.begin(), rows.end(), [](const std::pair<std::string, ProfAcc>& a, const std::pair<std::string, ProfAcc>& b)
		{ return a.second.update + a.second.shadow + a.second.draw > b.second.update + b.second.shadow + b.second.draw; });
	if (ImGui::BeginTable("prof", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
	{
		ImGui::TableSetupColumn("Object");
		ImGui::TableSetupColumn("Update");
		ImGui::TableSetupColumn("Shadow");
		ImGui::TableSetupColumn("Draw");
		ImGui::TableHeadersRow();
		for (const auto& r : rows)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::TextUnformatted(r.first.c_str());
			ImGui::TableNextColumn(); ImGui::Text("%.2f", r.second.update / frames);
			ImGui::TableNextColumn(); ImGui::Text("%.2f", r.second.shadow / frames);
			ImGui::TableNextColumn(); ImGui::Text("%.2f", r.second.draw / frames);
		}
		ImGui::EndTable();
	}
	ImGui::TextDisabled("CPU ms per drawn frame. A big Present = the GPU is the bottleneck.");
	ImGui::TextDisabled("\"Object / part\" rows are parts of that object's own row (not extra).");
}


void Manager::Init()
{
	Renderer::Init();
	PostFX::Init();             // P5: HDR scene, bloom, tone mapping (shader\post*.cso)
	Lighting::Init();           // point-light constant buffer (b6)
	ShadowMap::Init();          // moon shadow map (t1, s1, b7)
	DebugUI::Init();
	GpuStats::Init();           // GPU counters for F1 -> GPU stats (D3D11 queries)
	SaveData::Load();          // settings + records from save\ in the game's folder
	LoadTranslations();        // asset\text\ja.txt
	Input::Init();
	Audio::InitMaster();
	Sfx::Init();               // hit, swing and mining sounds (asset\Audio\sfx)

	ChangeScene(new Title());	// the title loads its own models in Init (no loading screen first)
}


void Manager::Uninit()
{
	ModelRenderer::StopPreload();	// the title screen's background model loading
	if (m_Scene != nullptr)
		m_Scene->Uninit();

	for (GameObject* obj : m_GameObjects) {
		if (obj != nullptr) {
			obj->Uninit();
			delete obj;
			obj = nullptr;
		}
	}
	m_GameObjects.clear();
	ModelCache::Clear();        // preloaded scenes and textures no model took
	VFX::DropPreloaded();       // effect textures preloaded for a run that never started
	ModelRenderer::UnloadAll();	// the OBJ pool (nature models, weapons): buffers and textures

	GpuStats::Uninit();
	DebugUI::Uninit();
	Sfx::Uninit();
	Audio::UninitMaster();
	ShadowMap::Uninit();
	PostFX::Uninit();
	Lighting::Uninit();
	Renderer::Uninit();
	Input::Uninit();
}

void Manager::Update()
{
	float dt = 1.0f / 60.0f;
	Input::Update();
	DebugUI::BeginFrame();
	Lighting::BeginFrame();     // game objects add this frame's lights in Update

	// Where everything was before this update: drawing blends from here to the new position
	for (GameObject* obj : m_GameObjects)
		if (obj != nullptr)
			obj->SavePrevious();

	if (m_Scene != nullptr)
		m_Scene->Update();

	g_ProfUpdates++;
	ProfSec(SecUpdateAll, [] {
	for (GameObject* obj : m_GameObjects)
	{
		if (obj != nullptr) {
			Prof(obj, &ProfAcc::update, [obj] { obj->Update(); });
		}
	}
	});

	m_GameObjects.remove_if([](GameObject* object)
		{
			return object->Destory();
		});

	if (m_NextScene != nullptr)
	{
		m_ChangeTime -= dt;
		if (m_ChangeTime < 0.0f)
		{
			if (m_Scene != nullptr)
			{
				m_Scene->Uninit();
				delete m_Scene;
			}

			for (GameObject* obj : m_GameObjects)
			{
				if (obj != nullptr) {
					obj->Uninit();
					delete obj;
					obj = nullptr;
				}
			}

			m_GameObjects.clear();

			m_Scene = m_NextScene;
			m_Scene->Init();


			m_NextScene = nullptr;
		}
	}


	// The game UI was built with ImGui during this update: finish it here. Every frame drawn
	// until the next update shows it (DebugUI::Draw).
	DebugUI::EndFrame();
}

void Manager::Draw(float Alpha)
{
	m_RenderAlpha = Alpha;
	for (GameObject* obj : m_GameObjects)
		obj->BeginInterpolate(Alpha);

	GpuStats::BeginFrame();     // the GPU counts vertices, triangles, pixels and time from here
	Renderer::Begin();
	Lighting::Upload();         // nearest 16 lights -> shader

	ProfSec(SecShadows, [] {
	ShadowMap::BeginPass(Lighting::FocusX(), Lighting::FocusZ());
	// Static shadow cache (the title): start each map from the saved depth of the parts that
	// never move (drawing and saving it first if there is none yet), then every object draws
	// only what moves. Without a static caster: everything, every pass, as before.
	auto drawCasters = [](int face)
	{
		if (GameObject* caster = ShadowMap::StaticCaster())
		{
			if (!ShadowMap::RestoreStatic(face))
			{
				ShadowMap::SetPhase(ShadowMap::kStaticOnly);
				Prof(caster, &ProfAcc::shadow, [caster] { caster->DrawShadow(); });
				ShadowMap::SaveStatic(face);
			}
			ShadowMap::SetPhase(ShadowMap::kDynamicOnly);
		}
		for (GameObject* obj : m_GameObjects)
			Prof(obj, &ProfAcc::shadow, [obj] { obj->DrawShadow(); });
		ShadowMap::SetPhase(ShadowMap::kAll);
	};
	if (ShadowMap::MoonShadowsActive())         // skipped when moon shadows are off (saves a pass)
		drawCasters(-1);
	// Lamp shadows: the same casters again, once for each of the 6 cube faces around the lamp
	if (ShadowMap::LampShadowsActive())
		for (int face = 0; face < 6; face++)
		{
			ShadowMap::BeginLampFace(face);
			drawCasters(face);
		}
	ShadowMap::EndPass();
	});
	Renderer::BeginScenePass();     // F1 triangle view: wireframe from here to post FX

	Camera* camera = GetGameObj<Camera>();
	if (camera)
	{
		Vector3 forward = camera->GetFoward();
		Vector3 position = camera->GetPosition();

		for (GameObject* obj : m_GameObjects)
		{
			obj->CalcCameraZ(position, forward);
		}
		m_GameObjects.sort([](GameObject* a, GameObject* b)
			{
				return a->GetCameraZ() > b->GetCameraZ();
			});
	}

	for (int layer = 0; layer < 5; layer++)
	{
		if (layer == 4)
		{
			// P5: the world (layers 0..3) is done. The player's silhouette behind walls, then
			// bloom + tone mapping to the screen.
			if (Player* player = GetGameObj<Player>())
				player->DrawSilhouette();
			Renderer::EndScenePass();   // post FX, 2D and the UI are always solid
			ProfSec(SecPostFX, [] { PostFX::Apply(); });
		}
		for (GameObject* obj : m_GameObjects)
			if (obj->GetLayer() == layer)
				Prof(obj, &ProfAcc::draw, [obj] { obj->Draw(); });
	}
	GpuStats::EndFrame();       // ... to here (the F1 panel is not counted)
	ProfSec(SecDebugUI, [] { DebugUI::Draw(); });

	for (GameObject* obj : m_GameObjects)
		obj->EndInterpolate();
	ProfSec(SecPresent, [] { Renderer::End(); });
	ProfFrameEnd();
}
