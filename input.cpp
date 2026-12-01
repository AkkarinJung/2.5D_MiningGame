
#include "main.h"
#include "input.h"
#include "DebugUI.h"


BYTE Input::m_OldKeyState[256];
BYTE Input::m_KeyState[256];
int  Input::m_MouseX = 0;
int  Input::m_MouseY = 0;
bool Input::m_MouseInside = false;
bool Input::m_MouseMoved = false;


void Input::Init()
{

	memset( m_OldKeyState, 0, 256 );
	memset( m_KeyState, 0, 256 );

}

void Input::Uninit()
{


}

void Input::Update()
{

	memcpy( m_OldKeyState, m_KeyState, 256 );

	GetKeyboardState( m_KeyState );
	if (DebugUI::WantsKeyboard())
		memset(m_KeyState, 0, 256);

	// Mouse position in client pixels (= back-buffer pixels, see Screen.h)
	POINT p{};
	GetCursorPos(&p);
	ScreenToClient(GetWindow(), &p);
	RECT client{};
	GetClientRect(GetWindow(), &client);
	m_MouseMoved = (p.x != m_MouseX || p.y != m_MouseY);
	m_MouseX = p.x;
	m_MouseY = p.y;
	m_MouseInside = p.x >= 0 && p.y >= 0 && p.x < client.right && p.y < client.bottom &&
		GetForegroundWindow() == GetWindow();

	// Clicks on ImGui windows (skill button, craft menu, F1) or outside the game are not game input
	if (DebugUI::WantsMouse() || !m_MouseInside)
	{
		m_KeyState[VK_LBUTTON] = 0;
		m_KeyState[VK_RBUTTON] = 0;
		m_KeyState[VK_MBUTTON] = 0;
	}

}

bool Input::GetKeyPress(BYTE KeyCode)
{
	return (m_KeyState[KeyCode] & 0x80);
}

bool Input::AnyMouseButton()
{
	return GetKeyPress(VK_LBUTTON) || GetKeyPress(VK_RBUTTON) || GetKeyPress(VK_MBUTTON);
}

bool Input::GetKeyTrigger(BYTE KeyCode)
{
	return ((m_KeyState[KeyCode] & 0x80) && !(m_OldKeyState[KeyCode] & 0x80));
}
