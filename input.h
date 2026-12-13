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

	// ---- Controller: an Xbox pad (XInput) or a PS5 DualSense / DualSense Edge (read directly
	// over USB or Bluetooth, no extra software). PlayStation buttons count as their Xbox twins:
	// Cross = A, Circle = B, Square = X, Triangle = Y, L1 / R1 = LB / RB, L2 / R2 = LT / RT,
	// Create = View, Options = Menu.
	// The pad's buttons press the keyboard keys they stand for, so all the
	// keyboard checks work with it too (see kPadMap in input.cpp):
	//   RT / X: J (attack, mine)     LT / A: K (class skill), A also Enter (confirm)
	//   RB / Y: Z (weapon skill)     LB: E (bomb)
	//   D-pad up: Q + Up arrow (potion)   D-pad down: F + Down arrow (torch)
	//   D-pad left / right, left stick: the arrow keys (menus)
	//   View: C (craft)              Menu: Esc (options)
	// The sticks are read as values; B is read with PadTrigger (Back in menus only).
	enum PadButton { PadA, PadB, PadX, PadY, PadLB, PadRB, PadLT, PadRT, PadView, PadMenu,
	                 PadUp, PadDown, PadLeft, PadRight, PadButtonCount };
	static bool  PadConnected() { return m_PadConnected; }
	static bool  PadPress(PadButton button) { return m_Pad[button]; }
	static bool  PadTrigger(PadButton button) { return m_Pad[button] && !m_OldPad[button]; }
	// Sticks, -1..1 after the dead zone, y up (push forward = +y)
	static float PadLX() { return m_LX; }
	static float PadLY() { return m_LY; }
	static float PadRX() { return m_RX; }
	static float PadRY() { return m_RY; }
	// Options > Controls: which input the game uses and shows hints for.
	//   Auto: keyboard and mouse first; the hints switch to the controller when it is used and
	//         back when the keyboard or mouse is (both at once: keyboard). An Xbox pad is
	//         read before a DualSense (Steam can show a DualSense as an Xbox pad too).
	//   Keyboard: the controller is not read.   Xbox / PlayStation: only that controller,
	//   its hints always (the keyboard and mouse still work).
	enum ControlMode { ControlAuto, ControlKeyboard, ControlXbox, ControlPlayStation, ControlModeCount };
	static int&  ControlModeSetting() { return m_ControlMode; }
	// Show controller hints (else keyboard and mouse ones)
	static bool  UsingPad() { return m_UsingPad; }
	// The hints use PlayStation symbols (a DualSense is in use, or PlayStation is chosen)
	static bool  PlayStationStyle();
	// What is connected, for Options: "Xbox controller", "DualSense (USB)", ... or "" for none
	static const char* PadName();
	// The pad in use is one ImGui's own backend cannot see (a DualSense, or an Xbox pad that is
	// not the first one): DebugUI passes its buttons to ImGui so the menus work with it too
	static bool  PadNeedsImGuiFeed();
	// Rumble: strength 0..1 for seconds. Overlapping calls keep the stronger one. Off when
	// RumbleEnabled() is false (Options) or no pad is connected.
	static void  Rumble(float strength, float seconds);
	static bool& RumbleEnabled() { return m_RumbleEnabled; }

private:
	static void  UpdatePad();
	static bool  m_PadConnected;
	static bool  m_Pad[PadButtonCount], m_OldPad[PadButtonCount];
	static float m_LX, m_LY, m_RX, m_RY;
	static bool  m_UsingPad;
	static int   m_ControlMode;
	static bool  m_RumbleEnabled;
	static float m_RumbleStrength, m_RumbleTime;
};
