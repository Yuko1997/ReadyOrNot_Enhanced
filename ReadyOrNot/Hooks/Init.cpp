#include "pch.h"
#include "Engine.h"
#include "DX12Backend.hpp"
#include <cmath>


DXGI_SWAP_CHAIN_DESC Engine::sd = {};
Engine::tPresent Engine::oPresent = nullptr;
Engine::tPresent1 Engine::oPresent1 = nullptr;
bool Engine::bD3D12 = false;
float Engine::UIScale = 1.0f;
LPVOID Engine::PresentAddr = nullptr;
LPVOID Engine::Present1Addr = nullptr;
IDXGISwapChain* Engine::pSwapChain = nullptr;
ID3D11Device* Engine::pDevice = nullptr;
ID3D11DeviceContext* Engine::pContext = nullptr;
ID3D11RenderTargetView* Engine::pRenderTargetView = nullptr;
Engine::tResizeBuffers Engine::oResizeBuffers;

bool HookPresentLocal();

bool Engine::HookPresent()
{
	if (!HookPresentLocal())
		return false;

	return true;
}

bool Engine::InitImGui(HWND hwnd)
{
	if (!Engine::pDevice || !Engine::pContext) {
		std::cout << "[ERROR] Device or Context is null...\n";
		return false;
	}

	if (!InitImGuiCommon(hwnd))
		return false;

	if (!ImGui_ImplDX11_Init(Engine::pDevice, Engine::pContext)) {
		std::cout << "[ERROR] ImGui_ImplDX11_Init failed\n";
		ImGui_ImplWin32_Shutdown();
		return false;
	}

	if (Engine::pSwapChain) { // Create render target if we have a valid swapchain
		ID3D11Texture2D* pBackBuffer = nullptr;
		HRESULT hr = Engine::pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&pBackBuffer);
		if (SUCCEEDED(hr)) {
			hr = Engine::pDevice->CreateRenderTargetView(pBackBuffer, nullptr, &Engine::pRenderTargetView);
			if (SUCCEEDED(hr)) {
				std::cout << "[InitImGui] Render target view created successfully\n";
			}
			else {
				std::cout << "[ERROR] Failed to create render target view: " << std::hex << hr << std::endl;
			}
			pBackBuffer->Release();
		}
		else {
			std::cout << "[ERROR] Failed to get back buffer: " << std::hex << hr << std::endl;
		}
	}

	std::cout << "[InitImGui] ImGui initialized successfully (D3D11)\n";
	return true;
}

bool Engine::InitImGuiCommon(HWND hwnd)
{
	if (!hwnd) {
		std::cout << "[ERROR] HWND is null...\n";
		return false;
	}

	// Setup ImGui context
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();

	if (!ImGui::GetCurrentContext()) 
	{
		std::cout << "[ERROR] ImGui::CreateContext failed\n";
		return false;
	}

	// Setup Platform backend
	if (!ImGui_ImplWin32_Init(hwnd)) {
		std::cout << "[ERROR] ImGui_ImplWin32_Init failed\n";
		return false;
	}

	ImGuiIO& io = ImGui::GetIO(); (void)io;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Controller Controls
	io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

	// Compute High-DPI UI scale (prefer OS DPI scale, fall back to buffer resolution vs 1080p)
	const float dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);
	const float resScale = (Engine::sd.BufferDesc.Height > 0) ? ((float)Engine::sd.BufferDesc.Height / 1080.0f) : 1.0f;
	float uiScale = (dpiScale > 1.01f) ? dpiScale : (resScale > 1.25f ? resScale : 1.0f);
	if (uiScale < 1.0f) uiScale = 1.0f;
	if (uiScale > 2.5f) uiScale = 2.5f;
	Engine::UIScale = uiScale;

	const float fontSize = std::round(18.0f * Engine::UIScale);

	// Load Windows system Chinese font (Microsoft YaHei)
	char winDir[MAX_PATH];
	GetWindowsDirectoryA(winDir, MAX_PATH);
	std::string fontPath = std::string(winDir) + "\\Fonts\\msyh.ttc";
	
	std::cout << "[FontDebug] Target Font Path: " << fontPath << std::endl;

	ImFont* font = nullptr;
	if (GetFileAttributesA(fontPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
		std::cout << "[FontDebug] Font file found on disk." << std::endl;
		font = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), fontSize, NULL, io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
		if (font) {
			std::cout << "[FontDebug] Font loaded successfully into ImGui." << std::endl;
		} else {
			std::cout << "[FontDebug] ERROR: ImGui failed to load the font file." << std::endl;
		}
	} else {
		std::cout << "[FontDebug] ERROR: Font file NOT found at: " << fontPath << std::endl;
	}

	if (!font) {
		std::cout << "[FontDebug] Falling back to default font (No Chinese support)." << std::endl;
		ImFontConfig cfg;
		cfg.SizePixels = std::round(13.0f * Engine::UIScale);
		io.Fonts->AddFontDefault(&cfg);
	}

	io.MouseDrawCursor = true;  // Let ImGui draw the cursor

	if (Engine::sd.BufferDesc.Width > 0 && Engine::sd.BufferDesc.Height > 0) {
		io.DisplaySize = ImVec2((float)Engine::sd.BufferDesc.Width, (float)Engine::sd.BufferDesc.Height);
	}

	ImGui::StyleColorsDark();
	ImGui::GetStyle().ScaleAllSizes(Engine::UIScale);

	DX12::Log("[Init] UI scale=%.2f (dpi=%.2f res=%.2f buffer=%ux%u font=%.0fpx)",
		Engine::UIScale, dpiScale, resScale,
		(unsigned)Engine::sd.BufferDesc.Width, (unsigned)Engine::sd.BufferDesc.Height,
		fontSize);

	return true;
}

// Attach Hook
bool Engine::HookResizeBuffers()
{
	if (!Engine::pSwapChain) return false;

	void** vTable = *reinterpret_cast<void***>(Engine::pSwapChain);
	if (!vTable || !vTable[13]) return false;

	const MH_STATUS CreateStatus = MH_CreateHook(vTable[13], (LPVOID)&Engine::hkResizeBuffers, reinterpret_cast<LPVOID*>(&Engine::oResizeBuffers));
	if (CreateStatus != MH_OK && CreateStatus != MH_ERROR_ALREADY_CREATED)
		return false;

	const MH_STATUS EnableStatus = MH_EnableHook(vTable[13]);
	return EnableStatus == MH_OK || EnableStatus == MH_ERROR_ENABLED;
}

namespace
{
	LPVOID ResolveJumpChain(LPVOID Addr, int MaxHops = 6)
	{
		uint8_t* Cur = static_cast<uint8_t*>(Addr);
		for (int Hop = 0; Hop < MaxHops && Cur; ++Hop)
		{
			if (IsBadReadPtr(Cur, 14))
				break;

			uint8_t* Next = nullptr;
			if (Cur[0] == 0xE9)
			{
				const int32_t Rel = *reinterpret_cast<const int32_t*>(Cur + 1);
				Next = Cur + 5 + Rel;
			}
			else if (Cur[0] == 0xFF && Cur[1] == 0x25)
			{
				const int32_t Disp = *reinterpret_cast<const int32_t*>(Cur + 2);
				uint8_t* PtrAddr = Cur + 6 + Disp;
				if (!IsBadReadPtr(PtrAddr, sizeof(void*)))
					Next = *reinterpret_cast<uint8_t* const*>(PtrAddr);
			}
			else if (Cur[0] == 0x48 && Cur[1] == 0xB8 && Cur[10] == 0xFF && Cur[11] == 0xE0)
			{
				Next = *reinterpret_cast<uint8_t* const*>(Cur + 2);
			}
			else
			{
				break;
			}

			if (!Next || Next == Cur || IsBadReadPtr(Next, 5))
				break;

			DX12::Log("[Init] ResolveJumpChain hop=%d %p -> %p", Hop, (void*)Cur, (void*)Next);
			Cur = Next;
		}
		return Cur;
	}
}

bool HookPresentLocal()
{
	LPVOID presentAddr = nullptr;
	LPVOID present1Addr = nullptr;

	if (Engine::pSwapChain)
	{
		void** vTable = *reinterpret_cast<void***>(Engine::pSwapChain);
		if (!vTable || !vTable[8])
		{
			printf("[ERROR] Failed to get SwapChain vTable...\n");
			DX12::Log("[Init] HookPresentLocal: existing pSwapChain vTable invalid");
			return false;
		}

		presentAddr = (LPVOID)vTable[8];
		IDXGISwapChain1* sc1 = nullptr;
		if (SUCCEEDED(Engine::pSwapChain->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&sc1))) && sc1)
		{
			void** vTable1 = *reinterpret_cast<void***>(sc1);
			if (vTable1 && vTable1[22])
				present1Addr = (LPVOID)vTable1[22];
			sc1->Release();
		}
		DX12::Log("[Init] HookPresentLocal: got PresentAddr=%p Present1Addr=%p from existing pSwapChain", presentAddr, present1Addr);

		Engine::pSwapChain->Release(); Engine::pSwapChain = nullptr;
		if (Engine::pContext) { Engine::pContext->Release(); Engine::pContext = nullptr; }
		if (Engine::pDevice) { Engine::pDevice->Release(); Engine::pDevice = nullptr; }
		DX12::Log("[Init] HookPresentLocal: existing swapchain resources released");
	}
	else
	{
		WNDCLASSA wc = { 0 };
		wc.lpfnWndProc = DefWindowProcA;
		wc.hInstance = GetModuleHandleA(nullptr);
		wc.lpszClassName = "DummyWindowClass";
		RegisterClassA(&wc);

		HWND dummyHwnd = CreateWindowA("DummyWindowClass", "Dummy Window", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
		if (!dummyHwnd)
		{
			printf("[ERROR] Failed to create dummy window...\n");
			DX12::Log("[Init] HookPresentLocal: failed to create dummy window (err=%lu)", GetLastError());
			UnregisterClassA("DummyWindowClass", wc.hInstance);
			return false;
		}

		DXGI_SWAP_CHAIN_DESC dummySd = {};
		dummySd.BufferCount = 1;
		dummySd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		dummySd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		dummySd.OutputWindow = dummyHwnd;
		dummySd.SampleDesc.Count = 1;
		dummySd.SampleDesc.Quality = 0;
		dummySd.Windowed = TRUE;
		dummySd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
		dummySd.BufferDesc.Width = 1;
		dummySd.BufferDesc.Height = 1;
		dummySd.BufferDesc.RefreshRate.Numerator = 60;
		dummySd.BufferDesc.RefreshRate.Denominator = 1;

		D3D_FEATURE_LEVEL FeatureLevel;
		D3D_FEATURE_LEVEL FeatureLevelsRequested = D3D_FEATURE_LEVEL_11_0;
		IDXGISwapChain* dummySwapChain = nullptr;
		ID3D11Device* dummyDevice = nullptr;
		ID3D11DeviceContext* dummyContext = nullptr;

		DX12::Log("[Init] HookPresentLocal: creating dummy swapchain");
		const HRESULT hr = D3D11CreateDeviceAndSwapChain(
			nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
			&FeatureLevelsRequested, 1, D3D11_SDK_VERSION,
			&dummySd, &dummySwapChain, &dummyDevice, &FeatureLevel, &dummyContext);

		if (SUCCEEDED(hr) && dummySwapChain)
		{
			void** vTable = *reinterpret_cast<void***>(dummySwapChain);
			if (vTable && vTable[8])
			{
				presentAddr = (LPVOID)vTable[8];
				IDXGISwapChain1* sc1 = nullptr;
				if (SUCCEEDED(dummySwapChain->QueryInterface(__uuidof(IDXGISwapChain1), reinterpret_cast<void**>(&sc1))) && sc1)
				{
					void** vTable1 = *reinterpret_cast<void***>(sc1);
					if (vTable1 && vTable1[22])
						present1Addr = (LPVOID)vTable1[22];
					sc1->Release();
				}
				DX12::Log("[Init] HookPresentLocal: got PresentAddr=%p Present1Addr=%p from dummy swapchain", presentAddr, present1Addr);
			}
			else
			{
				printf("[ERROR] Failed to get SwapChain vTable...\n");
				DX12::Log("[Init] HookPresentLocal: dummy swapchain vTable invalid");
			}
		}
		else
		{
			printf("[ERROR] D3D11CreateDeviceAndSwapChain failed...\n");
			DX12::Log("[Init] HookPresentLocal: D3D11CreateDeviceAndSwapChain failed (hr=0x%08lX)", hr);
		}

		// Always release dummy COM objects and window BEFORE enabling the Present hook,
		// otherwise the game render thread can race into hkPresent during teardown.
		if (dummySwapChain) dummySwapChain->Release();
		if (dummyContext) dummyContext->Release();
		if (dummyDevice) dummyDevice->Release();
		DestroyWindow(dummyHwnd);
		UnregisterClassA("DummyWindowClass", wc.hInstance);
		DX12::Log("[Init] HookPresentLocal: dummy released");

		if (!presentAddr)
			return false;
	}

	LPVOID resolvedPresent = ResolveJumpChain(presentAddr);
	if (resolvedPresent != presentAddr)
		DX12::Log("[Init] HookPresentLocal: PresentAddr %p -> resolved %p", presentAddr, resolvedPresent);

	Engine::PresentAddr = resolvedPresent;
	Engine::oPresent = (Engine::tPresent)resolvedPresent;

	MH_STATUS createStatus = MH_CreateHook(Engine::PresentAddr, (LPVOID)&Engine::hkPresent, reinterpret_cast<LPVOID*>(&Engine::oPresent));
	if (createStatus != MH_OK && createStatus != MH_ERROR_ALREADY_CREATED && resolvedPresent != presentAddr)
	{
		DX12::Log("[Init] HookPresentLocal: resolved Present MH_CreateHook=%d, falling back to %p", (int)createStatus, presentAddr);
		Engine::PresentAddr = presentAddr;
		Engine::oPresent = (Engine::tPresent)presentAddr;
		createStatus = MH_CreateHook(Engine::PresentAddr, (LPVOID)&Engine::hkPresent, reinterpret_cast<LPVOID*>(&Engine::oPresent));
	}
	if (createStatus != MH_OK && createStatus != MH_ERROR_ALREADY_CREATED)
	{
		DX12::Log("[Init] HookPresentLocal: Present MH_CreateHook=%d", (int)createStatus);
		return false;
	}

	bool bPresent1Created = false;
	if (present1Addr && present1Addr != presentAddr)
	{
		LPVOID resolvedPresent1 = ResolveJumpChain(present1Addr);
		if (resolvedPresent1 != present1Addr)
			DX12::Log("[Init] HookPresentLocal: Present1Addr %p -> resolved %p", present1Addr, resolvedPresent1);

		if (resolvedPresent1 && resolvedPresent1 != Engine::PresentAddr)
		{
			Engine::Present1Addr = resolvedPresent1;
			Engine::oPresent1 = (Engine::tPresent1)resolvedPresent1;
			MH_STATUS create1 = MH_CreateHook(Engine::Present1Addr, (LPVOID)&Engine::hkPresent1, reinterpret_cast<LPVOID*>(&Engine::oPresent1));
			if (create1 != MH_OK && create1 != MH_ERROR_ALREADY_CREATED && resolvedPresent1 != present1Addr && present1Addr != Engine::PresentAddr)
			{
				DX12::Log("[Init] HookPresentLocal: resolved Present1 MH_CreateHook=%d, falling back to %p", (int)create1, present1Addr);
				Engine::Present1Addr = present1Addr;
				Engine::oPresent1 = (Engine::tPresent1)present1Addr;
				create1 = MH_CreateHook(Engine::Present1Addr, (LPVOID)&Engine::hkPresent1, reinterpret_cast<LPVOID*>(&Engine::oPresent1));
			}
			DX12::Log("[Init] HookPresentLocal: Present1=%p create=%d", Engine::Present1Addr, (int)create1);
			if (create1 == MH_OK || create1 == MH_ERROR_ALREADY_CREATED)
				bPresent1Created = true;
		}
	}

	const MH_STATUS enableStatus = MH_EnableHook(Engine::PresentAddr);
	DX12::Log("[Init] HookPresentLocal: MH_CreateHook=%d MH_EnableHook=%d", (int)createStatus, (int)enableStatus);
	if (enableStatus != MH_OK && enableStatus != MH_ERROR_ENABLED)
		return false;

	if (bPresent1Created)
	{
		const MH_STATUS enable1 = MH_EnableHook(Engine::Present1Addr);
		DX12::Log("[Init] HookPresentLocal: Present1=%p enable=%d", Engine::Present1Addr, (int)enable1);
	}

	return true;
}
