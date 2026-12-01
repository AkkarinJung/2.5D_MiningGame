#pragma once


class Input
{
private:
	static BYTE m_OldKeyState[256];
	static BYTE m_KeyState[256];

	// Mouse: cursor in back-buffer pixels (the window's client area)
	static int  m_MouseX, m_MouseY;
	static bool m_MouseInside;      // the cursor is over the client area
	static bool m_MouseMoved;       // moved since the last update

public:
	static void Init();
	static void Uninit();
	static void Update();

	static bool GetKeyPress( BYTE KeyCode );
	static bool GetKeyTrigger( BYTE KeyCode );

	// Mouse buttons use the keys VK_LBUTTON, VK_RBUTTON and VK_MBUTTON. While the cursor is
	// over an ImGui window (skill button, craft menu, F1) they read as not pressed.
	static int  GetMouseX() { return m_MouseX; }
	static int  GetMouseY() { return m_MouseY; }
	static bool MouseInside() { return m_MouseInside; }
	static bool MouseMoved() { return m_MouseMoved; }
	static bool AnyMouseButton();               // left, right or middle pressed this update

};
