#pragma once

#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>

#define NOMINMAX
#include <windows.h>
#include <assert.h>
#include <functional>

#include <list>
#include <vector>
#include <algorithm>
#include <string>

#include <d3d11.h>
#pragma comment (lib, "d3d11.lib")

#include <DirectXMath.h>
using namespace DirectX;

#include "DirectXTex\\DirectXTex.h"

#if _DEBUG
#pragma comment(lib, "DirectXTex\\DirectXTex_Debug.lib")
#else
#pragma comment(lib, "DirectXTex\\DirectXTex_Release.lib")
#endif

#include "Vector3.h"

#pragma comment (lib, "winmm.lib")


// The size being drawn right now: follows the window (Screen.h: resolution and window mode)
#include "Screen.h"
#define SCREEN_WIDTH	(Screen::Width())
#define SCREEN_HEIGHT	(Screen::Height())


HWND GetWindow();

void Invoke(std::function<void()> Function, int Time);

