
#include "main.h"
#include "input.h"
#include "DebugUI.h"
#include "GameState.h"
#include <xinput.h>
#include <setupapi.h>
#include <cmath>
#include <thread>
#include <mutex>
#include <atomic>
#include <string>


BYTE Input::m_OldKeyState[256];
BYTE Input::m_KeyState[256];
int  Input::m_MouseX = 0;
int  Input::m_MouseY = 0;
bool Input::m_MouseInside = false;
bool Input::m_MouseMoved = false;

bool  Input::m_PadConnected = false;
bool  Input::m_Pad[PadButtonCount] = {};
bool  Input::m_OldPad[PadButtonCount] = {};
float Input::m_LX = 0.0f, Input::m_LY = 0.0f, Input::m_RX = 0.0f, Input::m_RY = 0.0f;
bool  Input::m_UsingPad = false;
int   Input::m_ControlMode = Input::ControlAuto;
bool  Input::m_RumbleEnabled = true;
float Input::m_RumbleStrength = 0.0f, Input::m_RumbleTime = 0.0f;

namespace
{
	const float kStickDeadZone = 0.24f; // of the full stick range
	const float kTriggerOn = 0.35f;     // LT / RT (L2 / R2) count as pressed past this
	const float kStickMenu = 0.55f;     // the left stick presses the arrow keys past this

	enum class Device { None, Xbox, DualSense };
	Device g_Device = Device::None;     // the pad read this update
	bool   g_KeyboardPresent = true;    // a keyboard is plugged in (Auto: keyboard first)

	// Each pad button and the keys it presses
	struct PadKeys { Input::PadButton button; BYTE key1, key2; };
	const PadKeys kPadMap[] =
	{
		{ Input::PadRT,    'J', 0 },
		{ Input::PadX,     'J', 0 },
		{ Input::PadLT,    'K', 0 },
		{ Input::PadA,     'K', VK_RETURN },
		{ Input::PadRB,    'Z', 0 },
		{ Input::PadY,     'Z', 0 },
		{ Input::PadLB,    'E', 0 },
		{ Input::PadUp,    'Q', VK_UP },
		{ Input::PadDown,  'F', VK_DOWN },
		{ Input::PadLeft,  VK_LEFT, 0 },
		{ Input::PadRight, VK_RIGHT, 0 },
		{ Input::PadView,  'C', 0 },
		{ Input::PadMenu,  VK_ESCAPE, 0 },
	};
	// A button pressed while a menu was open (card pick, prompt, craft, Options) does not
	// press its game keys until it is let go: A on "Back to game" must not also fire the skill
	bool g_MenuPress[Input::PadButtonCount] = {};

	// A stick (-1..1 each axis, y up) with a round dead zone, rescaled to start from 0 at its edge
	void Stick(float x, float y, float& outX, float& outY)
	{
		x = std::max(-1.0f, std::min(1.0f, x));
		y = std::max(-1.0f, std::min(1.0f, y));
		const float length = sqrtf(x * x + y * y);
		if (length <= kStickDeadZone)
		{
			outX = outY = 0.0f;
			return;
		}
		const float scaled = std::min(1.0f, (length - kStickDeadZone) / (1.0f - kStickDeadZone));
		outX = x / length * scaled;
		outY = y / length * scaled;
	}

	bool KeyboardPresent()
	{
		UINT count = 0;
		if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0)
			return true;                // cannot tell: assume one
		std::vector<RAWINPUTDEVICELIST> list(count);
		if (GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1)
			return true;
		for (UINT i = 0; i < count; i++)
			if (list[i].dwType == RIM_TYPEKEYBOARD)
				return true;
		return false;
	}

	// ================================================================ Xbox (XInput)
	// XInput is loaded at run time (as ImGui's Win32 backend does), so nothing has to be
	// linked and the game still starts on a PC without it
	typedef DWORD(WINAPI* XGetStateFn)(DWORD, XINPUT_STATE*);
	typedef DWORD(WINAPI* XSetStateFn)(DWORD, XINPUT_VIBRATION*);
	HMODULE     g_XInput = nullptr;
	XGetStateFn g_XGetState = nullptr;
	XSetStateFn g_XSetState = nullptr;
	int  g_XIndex = -1;                 // the pad in use (0..3), -1 = none
	int  g_XSearchWait = 0;             // updates until the next search (a missing pad is slow to ask)
	// Slots that answer but have not been used yet. Programs (Steam, DS4Windows / ViGEm, Parsec...)
	// make virtual Xbox pads that answer with no controller there, so a slot counts only once its
	// packet number (it changes with every button, stick or trigger change) has moved.
	bool  g_XPresent[XUSER_MAX_COUNT] = {};
	DWORD g_XPacket[XUSER_MAX_COUNT] = {};

	// ================================================================ PS5 DualSense (HID)
	// Read straight from the HID driver: hid.dll and setupapi.dll are loaded at run time too.
	// Input report 0x01 (USB, 64 bytes) or 0x31 (Bluetooth, 78 bytes, after feature report
	// 0x05 is read; before that Bluetooth sends a short 0x01 report). Rumble: output report
	// 0x02 (USB) or 0x31 with a CRC-32 (Bluetooth).
	struct HiddAttributes { ULONG Size; USHORT VendorID, ProductID, VersionNumber; };
	struct HidpCaps { USHORT Usage, UsagePage, InputReportByteLength, OutputReportByteLength,
	                  FeatureReportByteLength, Reserved[17], Counts[10]; };
	typedef void(__stdcall* HidGetHidGuidFn)(GUID*);
	typedef BOOLEAN(__stdcall* HidGetAttributesFn)(HANDLE, HiddAttributes*);
	typedef BOOLEAN(__stdcall* HidGetFeatureFn)(HANDLE, PVOID, ULONG);
	typedef BOOLEAN(__stdcall* HidGetPreparsedFn)(HANDLE, void**);
	typedef BOOLEAN(__stdcall* HidFreePreparsedFn)(void*);
	typedef LONG(__stdcall* HidPGetCapsFn)(void*, HidpCaps*);
	typedef HDEVINFO(WINAPI* SdGetClassDevsFn)(const GUID*, PCWSTR, HWND, DWORD);
	typedef BOOL(WINAPI* SdEnumInterfacesFn)(HDEVINFO, PSP_DEVINFO_DATA, const GUID*, DWORD, PSP_DEVICE_INTERFACE_DATA);
	typedef BOOL(WINAPI* SdGetDetailFn)(HDEVINFO, PSP_DEVICE_INTERFACE_DATA, PSP_DEVICE_INTERFACE_DETAIL_DATA_W, DWORD, PDWORD, PSP_DEVINFO_DATA);
	typedef BOOL(WINAPI* SdDestroyFn)(HDEVINFO);

	HMODULE g_Hid = nullptr, g_SetupApi = nullptr;
	HidGetHidGuidFn    g_HidGuid = nullptr;
	HidGetAttributesFn g_HidAttributes = nullptr;
	HidGetFeatureFn    g_HidFeature = nullptr;
	HidGetPreparsedFn  g_HidPreparsed = nullptr;
	HidFreePreparsedFn g_HidFreePreparsed = nullptr;
	HidPGetCapsFn      g_HidCaps = nullptr;
	SdGetClassDevsFn   g_SdClassDevs = nullptr;
	SdEnumInterfacesFn g_SdEnum = nullptr;
	SdGetDetailFn      g_SdDetail = nullptr;
	SdDestroyFn        g_SdDestroy = nullptr;

	const USHORT kSonyVendor = 0x054C;
	const USHORT kDualSense = 0x0CE6, kDualSenseEdge = 0x0DF2;

	struct DualSense
	{
		HANDLE handle = INVALID_HANDLE_VALUE;
		bool bluetooth = false;
		int inLen = 0, outLen = 0;
		OVERLAPPED readOv{}, writeOv{};
		bool readPending = false, writePending = false;
		BYTE readBuf[1024] = {};
		BYTE writeBuf[1024] = {};
		// the last report, decoded
		bool  have = false;
		float lx = 0, ly = 0, rx = 0, ry = 0, l2 = 0, r2 = 0;
		BYTE  face = 0x08, shoulder = 0;    // hat + face buttons, L1 R1 L2 R2 Create Options
	};
	DualSense g_Ds;

	// The search for a DualSense runs on its own thread (asking every HID device takes a few
	// milliseconds, which would hitch the game); the update picks up what it found
	std::thread g_ScanThread;
	std::atomic<bool> g_ScanBusy{ false };
	std::mutex g_ScanMutex;
	std::wstring g_ScanFound;           // device path, empty = none found
	int g_DsSearchWait = 0;

	void LoadHid()
	{
		g_Hid = LoadLibraryA("hid.dll");
		g_SetupApi = LoadLibraryA("setupapi.dll");
		if (!g_Hid || !g_SetupApi)
			return;
		g_HidGuid = (HidGetHidGuidFn)(void*)GetProcAddress(g_Hid, "HidD_GetHidGuid");
		g_HidAttributes = (HidGetAttributesFn)(void*)GetProcAddress(g_Hid, "HidD_GetAttributes");
		g_HidFeature = (HidGetFeatureFn)(void*)GetProcAddress(g_Hid, "HidD_GetFeature");
		g_HidPreparsed = (HidGetPreparsedFn)(void*)GetProcAddress(g_Hid, "HidD_GetPreparsedData");
		g_HidFreePreparsed = (HidFreePreparsedFn)(void*)GetProcAddress(g_Hid, "HidD_FreePreparsedData");
		g_HidCaps = (HidPGetCapsFn)(void*)GetProcAddress(g_Hid, "HidP_GetCaps");
		g_SdClassDevs = (SdGetClassDevsFn)(void*)GetProcAddress(g_SetupApi, "SetupDiGetClassDevsW");
		g_SdEnum = (SdEnumInterfacesFn)(void*)GetProcAddress(g_SetupApi, "SetupDiEnumDeviceInterfaces");
		g_SdDetail = (SdGetDetailFn)(void*)GetProcAddress(g_SetupApi, "SetupDiGetDeviceInterfaceDetailW");
		g_SdDestroy = (SdDestroyFn)(void*)GetProcAddress(g_SetupApi, "SetupDiDestroyDeviceInfoList");
	}

	bool HidReady()
	{
		return g_HidGuid && g_HidAttributes && g_HidFeature && g_HidPreparsed && g_HidFreePreparsed &&
			g_HidCaps && g_SdClassDevs && g_SdEnum && g_SdDetail && g_SdDestroy;
	}

	// Worker thread: the path of the first DualSense, or empty
	void ScanForDualSense()
	{
		std::wstring found;
		GUID guid;
		g_HidGuid(&guid);
		HDEVINFO set = g_SdClassDevs(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
		if (set != INVALID_HANDLE_VALUE)
		{
			SP_DEVICE_INTERFACE_DATA iface{};
			iface.cbSize = sizeof(iface);
			for (DWORD i = 0; found.empty() && g_SdEnum(set, nullptr, &guid, i, &iface); i++)
			{
				DWORD size = 0;
				g_SdDetail(set, &iface, nullptr, 0, &size, nullptr);
				if (size == 0)
					continue;
				std::vector<BYTE> buffer(size);
				auto* detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_W)buffer.data();
				detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
				if (!g_SdDetail(set, &iface, detail, size, nullptr, nullptr))
					continue;
				// no access rights needed just to read the vendor and product ids
				HANDLE h = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
				if (h == INVALID_HANDLE_VALUE)
					continue;
				HiddAttributes attr{};
				attr.Size = sizeof(attr);
				if (g_HidAttributes(h, &attr) && attr.VendorID == kSonyVendor &&
					(attr.ProductID == kDualSense || attr.ProductID == kDualSenseEdge))
					found = detail->DevicePath;
				CloseHandle(h);
			}
			g_SdDestroy(set);
		}
		std::lock_guard<std::mutex> lock(g_ScanMutex);
		g_ScanFound = found;
		g_ScanBusy = false;
	}

	void StartScan()
	{
		if (g_ScanBusy || !HidReady())
			return;
		if (g_ScanThread.joinable())
			g_ScanThread.join();        // the last search has ended (g_ScanBusy is false)
		g_ScanBusy = true;
		g_ScanThread = std::thread(ScanForDualSense);
	}

	void DsClose()
	{
		DualSense& d = g_Ds;
		if (d.handle != INVALID_HANDLE_VALUE)
		{
			CancelIoEx(d.handle, nullptr);
			DWORD got = 0;
			if (d.readPending)
				GetOverlappedResult(d.handle, &d.readOv, &got, TRUE);   // wait until the buffer is let go
			if (d.writePending)
				GetOverlappedResult(d.handle, &d.writeOv, &got, TRUE);
			CloseHandle(d.handle);
		}
		if (d.readOv.hEvent)
			CloseHandle(d.readOv.hEvent);
		if (d.writeOv.hEvent)
			CloseHandle(d.writeOv.hEvent);
		d = DualSense();
	}

	bool DsOpen(const std::wstring& path)
	{
		DsClose();
		DualSense& d = g_Ds;
		d.handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
			nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
		if (d.handle == INVALID_HANDLE_VALUE)
			return false;
		HidpCaps caps{};
		void* preparsed = nullptr;
		if (g_HidPreparsed(d.handle, &preparsed))
		{
			g_HidCaps(preparsed, &caps);
			g_HidFreePreparsed(preparsed);
		}
		d.inLen = std::min<int>(caps.InputReportByteLength, sizeof(d.readBuf));
		d.outLen = std::min<int>(caps.OutputReportByteLength, sizeof(d.writeBuf));
		if (d.inLen <= 0)
		{
			DsClose();
			return false;
		}
		d.bluetooth = d.inLen >= 78;    // USB reports are 64 bytes
		if (d.bluetooth)
		{
			// reading the calibration feature report switches Bluetooth to the full 0x31 report
			BYTE feature[1024] = {};
			feature[0] = 0x05;
			const ULONG len = std::max<ULONG>(41, std::min<ULONG>(caps.FeatureReportByteLength, sizeof(feature)));
			g_HidFeature(d.handle, feature, len);
		}
		d.readOv.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		d.writeOv.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
		return true;
	}

	// One input report -> sticks, triggers and buttons
	void DsDecode(const BYTE* b, DWORD len)
	{
		DualSense& d = g_Ds;
		int o = -1;
		if (b[0] == 0x31 && len >= 13)
			o = 2;                      // Bluetooth, full report
		else if (b[0] == 0x01 && !d.bluetooth && len >= 12)
			o = 1;                      // USB
		if (o > 0)
		{
			d.lx = b[o]; d.ly = b[o + 1]; d.rx = b[o + 2]; d.ry = b[o + 3];
			d.l2 = b[o + 4]; d.r2 = b[o + 5];
			d.face = b[o + 7]; d.shoulder = b[o + 8];
		}
		else if (b[0] == 0x01 && d.bluetooth && len >= 10)
		{
			// Bluetooth's short report (before the switch): the PS4 layout
			d.lx = b[1]; d.ly = b[2]; d.rx = b[3]; d.ry = b[4];
			d.face = b[5]; d.shoulder = b[6];
			d.l2 = b[8]; d.r2 = b[9];
		}
		else
			return;
		d.have = true;
	}

	// Reads every report that has arrived; false if the controller is gone
	bool DsPoll()
	{
		DualSense& d = g_Ds;
		for (int n = 0; n < 32; n++)        // keep the newest of what is waiting
		{
			DWORD got = 0;
			if (!d.readPending)
			{
				ResetEvent(d.readOv.hEvent);
				if (ReadFile(d.handle, d.readBuf, d.inLen, &got, &d.readOv))
				{
					DsDecode(d.readBuf, got);
					continue;
				}
				if (GetLastError() != ERROR_IO_PENDING)
					return false;
				d.readPending = true;
			}
			if (!GetOverlappedResult(d.handle, &d.readOv, &got, FALSE))
				return GetLastError() == ERROR_IO_INCOMPLETE;   // nothing new yet
			d.readPending = false;
			DsDecode(d.readBuf, got);
		}
		return true;
	}

	uint32_t Crc32(uint32_t crc, const BYTE* data, size_t len)
	{
		static uint32_t table[256];
		static bool made = false;
		if (!made)
		{
			for (uint32_t i = 0; i < 256; i++)
			{
				uint32_t c = i;
				for (int k = 0; k < 8; k++)
					c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
				table[i] = c;
			}
			made = true;
		}
		for (size_t i = 0; i < len; i++)
			crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
		return crc;
	}

	// Rumble: false if the last write is still going (try again next update)
	bool DsRumble(float strength)
	{
		DualSense& d = g_Ds;
		if (d.handle == INVALID_HANDLE_VALUE || d.outLen <= 0)
			return true;
		if (d.writePending)
		{
			DWORD got = 0;
			if (!GetOverlappedResult(d.handle, &d.writeOv, &got, FALSE) && GetLastError() == ERROR_IO_INCOMPLETE)
				return false;
			d.writePending = false;
		}
		BYTE* w = d.writeBuf;
		memset(w, 0, sizeof(d.writeBuf));
		const int size = d.bluetooth ? 78 : 48;
		const int o = d.bluetooth ? 2 : 1;
		w[0] = d.bluetooth ? 0x31 : 0x02;
		if (d.bluetooth)
			w[1] = 0x02;
		w[o + 0] = 0x01 | 0x02;         // rumble on, the speaker haptics off
		w[o + 2] = (BYTE)(std::min(1.0f, strength * 0.8f) * 255.0f);   // right motor: the light buzz
		w[o + 3] = (BYTE)(std::min(1.0f, strength) * 255.0f);          // left motor: the heavy one
		if (d.bluetooth)
		{
			const BYTE seed = 0xA2;
			uint32_t crc = Crc32(0xFFFFFFFFu, &seed, 1);
			crc = ~Crc32(crc, w, size - 4);
			w[size - 4] = (BYTE)crc; w[size - 3] = (BYTE)(crc >> 8);
			w[size - 2] = (BYTE)(crc >> 16); w[size - 1] = (BYTE)(crc >> 24);
		}
		// Windows wants the length of the longest output report (the rest is zeros)
		const DWORD len = (DWORD)std::max(size, d.outLen);
		ResetEvent(d.writeOv.hEvent);
		DWORD done = 0;
		if (!WriteFile(d.handle, w, len, &done, &d.writeOv) && GetLastError() == ERROR_IO_PENDING)
			d.writePending = true;
		return true;
	}

	float g_MotorSent = 0.0f;           // the strength last sent to the motors

	void SendMotors(float strength)
	{
		if (strength == g_MotorSent)
			return;
		if (g_Device == Device::Xbox && g_XSetState && g_XIndex >= 0)
		{
			XINPUT_VIBRATION v{};
			v.wLeftMotorSpeed = (WORD)(std::min(1.0f, strength) * 65535.0f);          // the heavy motor
			v.wRightMotorSpeed = (WORD)(std::min(1.0f, strength * 0.8f) * 65535.0f);  // the light buzz
			g_XSetState((DWORD)g_XIndex, &v);
		}
		else if (g_Device == Device::DualSense)
		{
			if (!DsRumble(strength))
				return;                 // busy: sent next update
		}
		g_MotorSent = strength;
	}
}


void Input::Init()
{

	memset( m_OldKeyState, 0, 256 );
	memset( m_KeyState, 0, 256 );

	const char* const dlls[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
	for (const char* dll : dlls)
		if ((g_XInput = LoadLibraryA(dll)) != nullptr)
			break;
	if (g_XInput)
	{
		g_XGetState = (XGetStateFn)(void*)GetProcAddress(g_XInput, "XInputGetState");
		g_XSetState = (XSetStateFn)(void*)GetProcAddress(g_XInput, "XInputSetState");
	}
	LoadHid();
	g_KeyboardPresent = KeyboardPresent();

}

void Input::Uninit()
{

	// never leave the pad buzzing: a DualSense stop message must not be cancelled by DsClose
	if (g_Device == Device::DualSense && g_Ds.handle != INVALID_HANDLE_VALUE)
	{
		DWORD got = 0;
		if (g_Ds.writePending)
			GetOverlappedResult(g_Ds.handle, &g_Ds.writeOv, &got, TRUE);   // the last message first
		g_Ds.writePending = false;
		g_MotorSent = -1.0f;
		SendMotors(0.0f);
		if (g_Ds.writePending)
		{
			// wait for "stop" to go out, at most half a second
			if (WaitForSingleObject(g_Ds.writeOv.hEvent, 500) != WAIT_OBJECT_0)
				CancelIoEx(g_Ds.handle, &g_Ds.writeOv);
			GetOverlappedResult(g_Ds.handle, &g_Ds.writeOv, &got, TRUE);
			g_Ds.writePending = false;
		}
	}
	else
		SendMotors(0.0f);
	if (g_ScanThread.joinable())
		g_ScanThread.join();
	DsClose();
	if (g_XInput)
		FreeLibrary(g_XInput);
	if (g_Hid)
		FreeLibrary(g_Hid);
	if (g_SetupApi)
		FreeLibrary(g_SetupApi);
	g_XInput = g_Hid = g_SetupApi = nullptr;
	g_XGetState = nullptr;
	g_XSetState = nullptr;
	g_HidGuid = nullptr;

}

// Reads the pad into m_Pad and the sticks: an Xbox pad first (Auto, Xbox), else a DualSense
// (Auto, PlayStation). Looks for one now and then if none is in use.
void Input::UpdatePad()
{
	memcpy(m_OldPad, m_Pad, sizeof(m_Pad));
	memset(m_Pad, 0, sizeof(m_Pad));
	m_LX = m_LY = m_RX = m_RY = 0.0f;
	m_PadConnected = false;
	const Device before = g_Device;
	g_Device = Device::None;

	const int mode = m_ControlMode;
	const bool wantXbox = mode == ControlAuto || mode == ControlXbox;
	const bool wantDs = mode == ControlAuto || mode == ControlPlayStation;
	const bool focused = GetForegroundWindow() == GetWindow();

	// ---- Xbox
	XINPUT_STATE state{};
	if (wantXbox && g_XGetState)
	{
		if (g_XIndex >= 0 && g_XGetState((DWORD)g_XIndex, &state) != ERROR_SUCCESS)
		{
			g_XPresent[g_XIndex] = false;      // unplugged: wait for a pad to be used again
			g_XIndex = -1;
		}
		if (g_XIndex < 0)
		{
			// Slots that answer (cheap to ask): the first one whose input changes is the pad in use
			for (DWORD i = 0; i < XUSER_MAX_COUNT && g_XIndex < 0; i++)
			{
				if (!g_XPresent[i])
					continue;
				if (g_XGetState(i, &state) != ERROR_SUCCESS)
					g_XPresent[i] = false;
				else if (state.dwPacketNumber != g_XPacket[i])
					g_XIndex = (int)i;
			}
			// Empty slots are slow to ask: look for new ones once a second
			if (g_XIndex < 0)
			{
				if (g_XSearchWait > 0)
					g_XSearchWait--;
				else
				{
					g_XSearchWait = 60;
					XINPUT_STATE probe{};
					for (DWORD i = 0; i < XUSER_MAX_COUNT; i++)
						if (!g_XPresent[i] && g_XGetState(i, &probe) == ERROR_SUCCESS)
						{
							g_XPresent[i] = true;    // answers; counts once it is used
							g_XPacket[i] = probe.dwPacketNumber;
						}
				}
			}
		}
		if (g_XIndex >= 0)
			g_Device = Device::Xbox;
	}
	else
	{
		g_XIndex = -1;
		for (bool& p : g_XPresent)
			p = false;                  // Xbox not wanted: start afresh when it is again
	}

	// ---- DualSense (only when no Xbox pad is in use)
	if (g_Device == Device::None && wantDs && HidReady())
	{
		if (g_Ds.handle == INVALID_HANDLE_VALUE && !g_ScanBusy)
		{
			std::wstring found;
			{
				std::lock_guard<std::mutex> lock(g_ScanMutex);
				found.swap(g_ScanFound);
			}
			if (!found.empty())
				DsOpen(found);
			else if (g_DsSearchWait > 0)
				g_DsSearchWait--;
			else
			{
				g_DsSearchWait = 120;   // look again in two seconds
				StartScan();
			}
		}
		if (g_Ds.handle != INVALID_HANDLE_VALUE)
		{
			if (DsPoll())
				g_Device = Device::DualSense;
			else
				DsClose();              // unplugged or switched off
		}
	}
	else if (g_Ds.handle != INVALID_HANDLE_VALUE)
		DsClose();                      // not wanted now (an Xbox pad, or another Options choice)

	if (g_Device != before)
		g_MotorSent = -1.0f;            // a new pad: send the motors again
	if (g_Device == Device::None)
		return;
	m_PadConnected = true;
	if (!focused)
		return;                         // the game is in the background: the pad does nothing

	if (g_Device == Device::Xbox)
	{
		const WORD b = state.Gamepad.wButtons;
		m_Pad[PadA] = (b & XINPUT_GAMEPAD_A) != 0;
		m_Pad[PadB] = (b & XINPUT_GAMEPAD_B) != 0;
		m_Pad[PadX] = (b & XINPUT_GAMEPAD_X) != 0;
		m_Pad[PadY] = (b & XINPUT_GAMEPAD_Y) != 0;
		m_Pad[PadLB] = (b & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
		m_Pad[PadRB] = (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
		m_Pad[PadLT] = state.Gamepad.bLeftTrigger > (BYTE)(kTriggerOn * 255.0f);
		m_Pad[PadRT] = state.Gamepad.bRightTrigger > (BYTE)(kTriggerOn * 255.0f);
		m_Pad[PadView] = (b & XINPUT_GAMEPAD_BACK) != 0;
		m_Pad[PadMenu] = (b & XINPUT_GAMEPAD_START) != 0;
		m_Pad[PadUp] = (b & XINPUT_GAMEPAD_DPAD_UP) != 0;
		m_Pad[PadDown] = (b & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
		m_Pad[PadLeft] = (b & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
		m_Pad[PadRight] = (b & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
		Stick(state.Gamepad.sThumbLX / 32767.0f, state.Gamepad.sThumbLY / 32767.0f, m_LX, m_LY);
		Stick(state.Gamepad.sThumbRX / 32767.0f, state.Gamepad.sThumbRY / 32767.0f, m_RX, m_RY);
	}
	else if (g_Ds.have)
	{
		const DualSense& d = g_Ds;
		const int hat = d.face & 0x0F;  // 0 = up, clockwise in eighths, 8 = none
		m_Pad[PadUp] = hat == 7 || hat == 0 || hat == 1;
		m_Pad[PadRight] = hat >= 1 && hat <= 3;
		m_Pad[PadDown] = hat >= 3 && hat <= 5;
		m_Pad[PadLeft] = hat >= 5 && hat <= 7;
		m_Pad[PadX] = (d.face & 0x10) != 0;         // Square
		m_Pad[PadA] = (d.face & 0x20) != 0;         // Cross
		m_Pad[PadB] = (d.face & 0x40) != 0;         // Circle
		m_Pad[PadY] = (d.face & 0x80) != 0;         // Triangle
		m_Pad[PadLB] = (d.shoulder & 0x01) != 0;    // L1
		m_Pad[PadRB] = (d.shoulder & 0x02) != 0;    // R1
		m_Pad[PadLT] = d.l2 > kTriggerOn * 255.0f;  // L2
		m_Pad[PadRT] = d.r2 > kTriggerOn * 255.0f;  // R2
		m_Pad[PadView] = (d.shoulder & 0x10) != 0;  // Create
		m_Pad[PadMenu] = (d.shoulder & 0x20) != 0;  // Options
		// 0..255 with 128 in the middle; y is 0 at the top
		Stick((d.lx - 128.0f) / 127.0f, (128.0f - d.ly) / 127.0f, m_LX, m_LY);
		Stick((d.rx - 128.0f) / 127.0f, (128.0f - d.ry) / 127.0f, m_RX, m_RY);
	}
}

bool Input::PlayStationStyle()
{
	if (m_ControlMode == ControlPlayStation)
		return true;
	if (m_ControlMode == ControlXbox)
		return false;
	return g_Device == Device::DualSense;
}

bool Input::PadNeedsImGuiFeed()
{
	return g_Device == Device::DualSense || (g_Device == Device::Xbox && g_XIndex != 0);
}

const char* Input::PadName()
{
	if (g_Device == Device::Xbox)
		return "Xbox controller";
	if (g_Device == Device::DualSense)
		return g_Ds.bluetooth ? "DualSense (Bluetooth)" : "DualSense (USB)";
	return "";
}

void Input::Rumble(float strength, float seconds)
{
	if (!m_RumbleEnabled || !m_PadConnected || strength <= 0.0f || seconds <= 0.0f)
		return;
	if (m_RumbleTime <= 0.0f || strength >= m_RumbleStrength)
	{
		m_RumbleStrength = std::min(1.0f, strength);
		m_RumbleTime = std::max(m_RumbleTime, seconds);
	}
	else
		m_RumbleTime = std::max(m_RumbleTime, seconds * 0.5f);   // a weaker one only stretches it a little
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

	// Keyboard or mouse used this update? (before the pad adds its keys) -> hints for them
	bool keyboard = m_MouseInside && m_MouseMoved;
	for (int k = 1; k < 256 && !keyboard; k++)
		if ((m_KeyState[k] & 0x80) && !(m_OldKeyState[k] & 0x80))
			keyboard = true;

	// ---- the controller: its buttons press their keys
	if (m_ControlMode < 0 || m_ControlMode >= ControlModeCount)
		m_ControlMode = ControlAuto;
	const bool wasConnected = m_PadConnected;
	UpdatePad();
	bool pad = std::fabs(m_LX) + std::fabs(m_LY) + std::fabs(m_RX) + std::fabs(m_RY) > 0.3f;
	for (int i = 0; i < PadButtonCount; i++)
		pad = pad || (m_Pad[i] && !m_OldPad[i]);
	const bool menu = MenuOpen();
	for (int i = 0; i < PadButtonCount; i++)
	{
		if (!m_Pad[i])
			g_MenuPress[i] = false;
		else if (!m_OldPad[i] && menu && i != PadView && i != PadMenu && i != PadLeft && i != PadRight)
			g_MenuPress[i] = true;          // View (C) and Menu (Esc) still close the menus; left / right pick cards
	}
	for (const PadKeys& map : kPadMap)
		if (m_Pad[map.button] && !g_MenuPress[map.button])
		{
			m_KeyState[map.key1] |= 0x80;
			if (map.key2)
				m_KeyState[map.key2] |= 0x80;
		}
	// the left stick also works as the arrow keys (menus; the game reads it as a value)
	if (m_LY > kStickMenu)  m_KeyState[VK_UP] |= 0x80;
	if (m_LY < -kStickMenu) m_KeyState[VK_DOWN] |= 0x80;
	if (m_LX < -kStickMenu) m_KeyState[VK_LEFT] |= 0x80;
	if (m_LX > kStickMenu)  m_KeyState[VK_RIGHT] |= 0x80;

	// ---- which hints to show
	if (m_ControlMode == ControlKeyboard)
		m_UsingPad = false;
	else if (m_ControlMode == ControlXbox || m_ControlMode == ControlPlayStation)
		m_UsingPad = true;
	else if (keyboard)
		m_UsingPad = false;             // Auto: the keyboard and mouse come first
	else if (pad)
		m_UsingPad = true;
	else if (!m_PadConnected)
		m_UsingPad = false;
	else if (!wasConnected && !g_KeyboardPresent)
		m_UsingPad = true;              // a pad just plugged in and no keyboard at all

	// ---- rumble: counts down in game updates (60 a second)
	if (m_RumbleTime > 0.0f)
		m_RumbleTime -= 1.0f / 60.0f;
	const bool on = m_RumbleEnabled && m_PadConnected && m_RumbleTime > 0.0f &&
		GetForegroundWindow() == GetWindow();
	if (!on)
		m_RumbleTime = 0.0f;
	SendMotors(on ? m_RumbleStrength : 0.0f);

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
