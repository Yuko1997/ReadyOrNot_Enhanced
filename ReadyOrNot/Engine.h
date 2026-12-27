#pragma once

#include <dxgi1_2.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

using namespace SDK;

struct Engine
{
	static bool HookPresent();
	static bool HookResizeBuffers();
	static bool InitImGuiCommon(HWND hwnd);
	static bool InitImGui(HWND hwnd);
	static bool bD3D12;
	static float UIScale;
	typedef HRESULT(__stdcall* tPresent)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
	typedef HRESULT(__stdcall* tPresent1)(IDXGISwapChain1* pSwapChain, UINT SyncInterval, UINT PresentFlags, const DXGI_PRESENT_PARAMETERS* pPresentParameters);
	static tPresent oPresent;
	static tPresent1 oPresent1;
	static LPVOID PresentAddr;
	static LPVOID Present1Addr;
	static IDXGISwapChain* pSwapChain;
	static ID3D11Device* pDevice;
	static ID3D11DeviceContext* pContext;
	static ID3D11RenderTargetView* pRenderTargetView;
	static DXGI_SWAP_CHAIN_DESC sd;
	// Function pointer type for IDXGISwapChain::ResizeBuffers
	typedef HRESULT(__stdcall* tResizeBuffers)(
		IDXGISwapChain* pSwapChain,
		UINT BufferCount,
		UINT Width,
		UINT Height,
		DXGI_FORMAT NewFormat,
		UINT SwapChainFlags
		);

	// Original pointer
	static tResizeBuffers oResizeBuffers;

	static HRESULT __stdcall hkPresent(IDXGISwapChain* SwapChain, UINT SyncInterval, UINT Flags);
	static HRESULT __stdcall hkPresent1(IDXGISwapChain1* SwapChain, UINT SyncInterval, UINT PresentFlags, const DXGI_PRESENT_PARAMETERS* PresentParameters);
	static HRESULT __stdcall hkResizeBuffers(IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags);
};

struct Hooks
{
	static void** vTable;
	static bool HookProcessEvent();
	static bool HookLobbyFiringRange();
	static bool HookSteamPersonaName();
};
