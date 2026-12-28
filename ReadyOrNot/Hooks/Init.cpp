#include "pch.h"
#include "Engine.h"
#include "DX12Backend.hpp"
#include <cmath>

DXGI_SWAP_CHAIN_DESC Engine::sd = {};
float Engine::UIScale = 1.0f;

bool Engine::InitImGuiCommon(HWND overlayHwnd, HWND dpiHwnd)
{
	if (!overlayHwnd) {
		std::cout << "[ERROR] Overlay HWND is null...\n";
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

	// Setup Platform backend on our standalone overlay window
	if (!ImGui_ImplWin32_Init(overlayHwnd)) {
		std::cout << "[ERROR] ImGui_ImplWin32_Init failed\n";
		return false;
	}

	ImGuiIO& io = ImGui::GetIO(); (void)io;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // Enable Keyboard Controls
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // Enable Controller Controls
	io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

	// Compute High-DPI UI scale (prefer OS DPI scale of game window, fall back to buffer resolution vs 1080p)
	HWND scaleTarget = dpiHwnd ? dpiHwnd : overlayHwnd;
	const float dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(scaleTarget);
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
		// ImGui 1.92 dynamic texture backend loads only the glyphs actually rendered on screen.
		font = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), fontSize);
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

	// Let Windows render the crisp native cursor when the overlay window owns input
	io.MouseDrawCursor = false;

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
