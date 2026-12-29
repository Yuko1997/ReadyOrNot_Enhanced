#pragma once

#include <dxgi.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

using namespace SDK;

struct Engine
{
	static bool InitImGuiCommon(HWND overlayHwnd, HWND dpiHwnd);
	static float UIScale;
	static DXGI_SWAP_CHAIN_DESC sd;
};

struct Hooks
{
	static void** vTable;
	static bool HookProcessEvent();
	static bool HookLobbyFiringRange();
	static bool HookSteamPersonaName();
	static bool HookNetworkGeoIp();
	static bool HookEosP2P();
	static std::string GetOriginalSteamPersonaName();
};
