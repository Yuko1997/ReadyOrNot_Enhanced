#include "pch.h"
#include "Engine.h"
#include "DX12Backend.hpp"
#include <cmath>


DXGI_SWAP_CHAIN_DESC Engine::sd = {};
Engine::tPresent Engine::oPresent = nullptr;
bool Engine::bD3D12 = false;
float Engine::UIScale = 1.0f;
LPVOID Engine::PresentAddr = nullptr;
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

bool HookPresentLocal()
{
	WNDCLASSA wc = { 0 };
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA(nullptr);
	wc.lpszClassName = "DummyWindowClass";
	RegisterClassA(&wc);

	ZeroMemory(&Engine::sd, sizeof(DXGI_SWAP_CHAIN_DESC));
	Engine::sd.BufferCount = 1;
	Engine::sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	Engine::sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	Engine::sd.OutputWindow = CreateWindowA("DummyWindowClass", "Dummy Window", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, nullptr, nullptr);
	Engine::sd.SampleDesc.Count = 1;
	Engine::sd.SampleDesc.Quality = 0;
	Engine::sd.Windowed = TRUE;
	Engine::sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
	Engine::sd.BufferDesc.Width = 1;
	Engine::sd.BufferDesc.Height = 1;
	Engine::sd.BufferDesc.RefreshRate.Numerator = 60;
	Engine::sd.BufferDesc.RefreshRate.Denominator = 1;

	if (!Engine::sd.OutputWindow)
	{
		printf("[ERROR] Failed to create dummy window...\n");
		return false;
	}

	D3D_FEATURE_LEVEL FeatureLevel;
	D3D_FEATURE_LEVEL FeatureLevelsRequested = D3D_FEATURE_LEVEL_11_0;

	if (Engine::pSwapChain)
	{
		void** vTable = *reinterpret_cast<void***>(Engine::pSwapChain);

		if (!vTable)
		{
			printf("[ERROR] Failed to get SwapChain vTable...\n");
			if (Engine::sd.OutputWindow) { DestroyWindow(Engine::sd.OutputWindow); Engine::sd.OutputWindow = nullptr; }
			UnregisterClassA("DummyWindowClass", GetModuleHandleA(nullptr));
			return false;
		}

		Engine::PresentAddr = (LPVOID)vTable[8];
		Engine::oPresent = (Engine::tPresent)vTable[8]; // store original

		MH_CreateHook(Engine::PresentAddr, (LPVOID)&Engine::hkPresent, reinterpret_cast<LPVOID*>(&Engine::oPresent));
		MH_EnableHook(Engine::PresentAddr);

		if (Engine::sd.OutputWindow) { DestroyWindow(Engine::sd.OutputWindow); Engine::sd.OutputWindow = nullptr; }
		UnregisterClassA("DummyWindowClass", GetModuleHandleA(nullptr));

		Engine::pSwapChain->Release(); Engine::pSwapChain = nullptr;
		if (Engine::pContext) { Engine::pContext->Release(); Engine::pContext = nullptr; }
		if (Engine::pDevice) { Engine::pDevice->Release(); Engine::pDevice = nullptr; }

		return true;
	}
	else
	{
		IDXGISwapChain* dummySwapChain = nullptr;
		ID3D11Device* dummyDevice = nullptr;
		ID3D11DeviceContext* dummyContext = nullptr;

		if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(
			nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
			&FeatureLevelsRequested, 1, D3D11_SDK_VERSION,
			&Engine::sd, &dummySwapChain, &dummyDevice, &FeatureLevel, &dummyContext)))
		{
			void** vTable = dummySwapChain ? *reinterpret_cast<void***>(dummySwapChain) : nullptr;
			if (!vTable || !vTable[8])
			{
				printf("[ERROR] Failed to get SwapChain vTable...\n");
				if (Engine::sd.OutputWindow) { DestroyWindow(Engine::sd.OutputWindow); Engine::sd.OutputWindow = nullptr; }
				UnregisterClassA("DummyWindowClass", GetModuleHandleA(nullptr));
				if (dummySwapChain) dummySwapChain->Release();
				if (dummyContext) dummyContext->Release();
				if (dummyDevice) dummyDevice->Release();
				return false;
			}

			Engine::PresentAddr = (LPVOID)vTable[8];
			Engine::oPresent = (Engine::tPresent)vTable[8]; // store original

			MH_CreateHook(Engine::PresentAddr, (LPVOID)&Engine::hkPresent, reinterpret_cast<LPVOID*>(&Engine::oPresent));
			MH_EnableHook(Engine::PresentAddr);

			if (Engine::sd.OutputWindow) { DestroyWindow(Engine::sd.OutputWindow); Engine::sd.OutputWindow = nullptr; }
			UnregisterClassA("DummyWindowClass", GetModuleHandleA(nullptr));

			dummySwapChain->Release();
			if (dummyContext) dummyContext->Release();
			if (dummyDevice) dummyDevice->Release();

			return true;
		}
		else
		{
			printf("[ERROR] D3D11CreateDeviceAndSwapChain failed...\n");
			if (Engine::sd.OutputWindow) { DestroyWindow(Engine::sd.OutputWindow); Engine::sd.OutputWindow = nullptr; }
			UnregisterClassA("DummyWindowClass", GetModuleHandleA(nullptr));

			if (dummySwapChain) dummySwapChain->Release();
			if (dummyContext) dummyContext->Release();
			if (dummyDevice) dummyDevice->Release();

			return false;
		}
	}

	return false;
}
