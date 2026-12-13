

#include "main.h"
#include "manager.h"
#include "FrameRate.h"
#include <thread>


const char* CLASS_NAME = "AppClass";
const char* WINDOW_NAME = "DX11ゲーム";

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);


HWND g_Window;

HWND GetWindow()
{
	return g_Window;
}


int APIENTRY WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{


	WNDCLASSEX wcex;
	{
		wcex.cbSize = sizeof(WNDCLASSEX);
		wcex.style = 0;
		wcex.lpfnWndProc = WndProc;
		wcex.cbClsExtra = 0;
		wcex.cbWndExtra = 0;
		wcex.hInstance = hInstance;
		wcex.hIcon = nullptr;
		wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
		wcex.hbrBackground = nullptr;
		wcex.lpszMenuName = nullptr;
		wcex.lpszClassName = CLASS_NAME;
		wcex.hIconSm = nullptr;

		RegisterClassEx(&wcex);


		// Created at the default size; Screen::Apply below moves it to the saved resolution and mode
		const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
		RECT rc = { 0, 0, (LONG)SCREEN_WIDTH, (LONG)SCREEN_HEIGHT };
		AdjustWindowRect(&rc, style, FALSE);

		g_Window = CreateWindowEx(0, CLASS_NAME, WINDOW_NAME, style, CW_USEDEFAULT, CW_USEDEFAULT,
			rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, hInstance, nullptr);
	}

	CoInitializeEx(nullptr, COINITBASE_MULTITHREADED);


	Manager::Init();
	Screen::Apply();            // resolution and window mode from settings.json



	ShowWindow(g_Window, nCmdShow);
	UpdateWindow(g_Window);




	timeBeginPeriod(1);     // Sleep(1) really sleeps about 1 ms

	// Fixed-step game logic, free-running drawing (see FrameRate.h):
	// Manager::Update always moves the game on by exactly 1/60 s, as many times as the real
	// time that passed needs. Manager::Draw runs as often as the frame limit allows and
	// blends between the last two updates.
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	auto Now = [&frequency]()
	{
		LARGE_INTEGER counter;
		QueryPerformanceCounter(&counter);
		return (double)counter.QuadPart / (double)frequency.QuadPart;
	};
	const double tick = 1.0 / FrameRate::kUpdatesPerSecond;
	double previous = Now();
	double accumulator = 0.0;
	double nextDraw = previous;
	// Unlimited FPS (no limit, no VSync): after each frame the GPU rests for 2/3 of the time
	// that frame took, so it is busy about 60% of the time instead of flat out
	const double kGpuShare = 0.6;
	double restUntil = previous;

	MSG msg = {};
	bool running = true;
	while (running)
	{
		while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				running = false;
				break;
			}
			TranslateMessage(&msg);
			DispatchMessage(&msg);
		}
		if (!running)
			break;

		const double now = Now();
		accumulator += now - previous;
		previous = now;
		if (accumulator > 0.25)
			accumulator = 0.25;    // after a stall (window drag, breakpoint): don't fast-forward

		while (accumulator >= tick)
		{
			Manager::Update();
			accumulator -= tick;
		}

		// Minimized: nothing can be seen, so draw nothing and rest. The game keeps updating
		// (about 10 times a second, catching up the missed ticks), so nothing stops or jumps.
		if (IsIconic(g_Window))
		{
			Sleep(100);
			continue;
		}

		// Frame limit: wait until the next frame is due. While another window is in front,
		// draw at most kBackgroundFps frames a second, so the GPU is not busy for nothing.
		const int kBackgroundFps = 30;
		const FrameRate::Settings& frameRate = FrameRate::GetSettings();
		int limit = frameRate.limit;
		const int sceneCap = FrameRate::SceneCap();     // title, class select, town: 60
		if (sceneCap > 0 && (limit == 0 || limit > sceneCap))
			limit = sceneCap;
		if (GetForegroundWindow() != g_Window && (limit == 0 || limit > kBackgroundFps))
			limit = kBackgroundFps;
		if (limit > 0)
		{
			const double wait = nextDraw - Now();
			if (wait > 0.0)
			{
				if (wait > 0.002)
					Sleep(1);      // most of the wait: sleep, the last moment: check again
				continue;
			}
			nextDraw += 1.0 / limit;
			if (nextDraw < now)
				nextDraw = now;   // fell behind: don't try to catch up
		}
		const bool unlimited = limit == 0 && !frameRate.vsync;
		if (unlimited)
		{
			const double wait = restUntil - Now();
			if (wait > 0.0)
			{
				if (wait > 0.002)
					Sleep(1);
				continue;
			}
		}

		Screen::ApplyIfRequested();     // a resolution / mode change from the UI, never mid-draw
		const double drawStart = Now();
		Manager::Draw((float)(accumulator / tick));
		const double drawEnd = Now();
		FrameRate::FrameDrawn(drawEnd);
		if (unlimited)
		{
			// the frame's time (drawing + Present, which waits while the GPU is behind), at most
			// 50 ms so one slow frame (a hitch) never causes a long pause
			const double busy = std::min(drawEnd - drawStart, 0.05);
			restUntil = drawEnd + busy * (1.0 / kGpuShare - 1.0);
		}
	}

	timeEndPeriod(1);

	UnregisterClass(CLASS_NAME, wcex.hInstance);

	Manager::Uninit();

	CoUninitialize();

	return (int)msg.wParam;
}




LRESULT CALLBACK WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam))
		return true;

	switch(uMsg)
	{
	case WM_DESTROY:
		PostQuitMessage(0);
		break;

	case WM_SIZE:               // the back buffer follows the window's client size
		if (wParam != SIZE_MINIMIZED)
			Screen::OnResize((int)LOWORD(lParam), (int)HIWORD(lParam));
		break;

	case WM_KEYDOWN:
		switch(wParam)
		{
		case VK_ESCAPE:
			//DestroyWindow(hWnd);
			break;
		}
		break;

	default:
		break;
	}

	return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

