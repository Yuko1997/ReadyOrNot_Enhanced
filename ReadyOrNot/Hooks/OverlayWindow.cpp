#include "pch.h"
#include "OverlayWindow.h"
#include "Engine.h"
#include "DX12Backend.hpp"
#include "GUI/Menu.h"
#include "Config/ConfigManager.h"

#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <thread>
#include <atomic>
#include <cstring>

#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

extern bool SettingsLoaded;
extern std::atomic<bool> Cleaning;

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{
	constexpr wchar_t kOverlayClassName[] = L"ReadyOrNot_Enhanced_Overlay";
	constexpr wchar_t kOverlayWindowTitle[] = L"ReadyOrNot Overlay";

	std::thread g_Thread;
	std::atomic<bool> g_StopRequested{ false };
	std::atomic<bool> g_Running{ false };
	std::atomic<bool> g_InitDone{ false };
	std::atomic<bool> g_InitSucceeded{ false };
	std::atomic<DWORD> g_OverlayThreadId{ 0 };
	std::atomic<float> g_OverlaySizeW{ 0.0f };
	std::atomic<float> g_OverlaySizeH{ 0.0f };
	std::function<void()> g_OnFrame;

	HWND g_OverlayHwnd = nullptr;
	HWND g_GameHwnd = nullptr;
	HINSTANCE g_ModuleInstance = nullptr;
	bool g_ClassRegistered = false;

	ID3D11Device* g_Device = nullptr;
	ID3D11DeviceContext* g_Context = nullptr;
	ID3D11Texture2D* g_OffscreenTex = nullptr;
	ID3D11RenderTargetView* g_RTV = nullptr;
	IDCompositionDevice* g_DCompDevice = nullptr;
	IDCompositionSurface* g_DCompSurface = nullptr;
	IDCompositionTarget* g_DCompTarget = nullptr;
	IDCompositionVisual* g_DCompVisual = nullptr;

	UINT g_Width = 0;
	UINT g_Height = 0;
	int g_PosX = 0;
	int g_PosY = 0;
	bool g_OverlayVisible = false;
	bool g_MenuInteractive = false;

	template <typename T>
	void SafeRelease(T*& ptr)
	{
		if (ptr)
		{
			ptr->Release();
			ptr = nullptr;
		}
	}

	struct FindWindowCtx
	{
		DWORD Pid = 0;
		HWND BestHwnd = nullptr;
		bool BestIsUnreal = false;
		LONG BestArea = 0;
	};

	BOOL CALLBACK EnumGameWindowProc(HWND hwnd, LPARAM lParam)
	{
		FindWindowCtx* ctx = reinterpret_cast<FindWindowCtx*>(lParam);
		DWORD pid = 0;
		GetWindowThreadProcessId(hwnd, &pid);
		if (pid != ctx->Pid)
			return TRUE;
		if (!IsWindowVisible(hwnd))
			return TRUE;
		if (GetWindow(hwnd, GW_OWNER) != nullptr)
			return TRUE;

		wchar_t className[128] = {};
		GetClassNameW(hwnd, className, 128);
		if (wcscmp(className, kOverlayClassName) == 0 || wcscmp(className, L"ConsoleWindowClass") == 0)
			return TRUE;

		RECT rc = {};
		if (!GetClientRect(hwnd, &rc))
			return TRUE;
		const LONG w = rc.right - rc.left;
		const LONG h = rc.bottom - rc.top;
		if (w < 320 || h < 200)
			return TRUE;

		const bool isUnreal = (wcscmp(className, L"UnrealWindow") == 0);
		const LONG area = w * h;
		if ((isUnreal && !ctx->BestIsUnreal) ||
			(isUnreal == ctx->BestIsUnreal && area > ctx->BestArea))
		{
			ctx->BestHwnd = hwnd;
			ctx->BestIsUnreal = isUnreal;
			ctx->BestArea = area;
		}
		return TRUE;
	}

	HWND FindGameWindow()
	{
		FindWindowCtx ctx;
		ctx.Pid = GetCurrentProcessId();
		EnumWindows(EnumGameWindowProc, reinterpret_cast<LPARAM>(&ctx));
		return ctx.BestHwnd;
	}

	bool GetGameClientRectScreen(HWND gameHwnd, int& outX, int& outY, UINT& outW, UINT& outH)
	{
		RECT rc = {};
		if (!GetClientRect(gameHwnd, &rc))
			return false;
		const int w = rc.right - rc.left;
		const int h = rc.bottom - rc.top;
		if (w <= 0 || h <= 0)
			return false;

		POINT pt{ 0, 0 };
		if (!ClientToScreen(gameHwnd, &pt))
			return false;

		outX = pt.x;
		outY = pt.y;
		outW = static_cast<UINT>(w);
		outH = static_cast<UINT>(h);
		return true;
	}

	LRESULT CALLBACK OverlayWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		if (ImGui::GetCurrentContext())
		{
			if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
				return TRUE;
		}

		switch (msg)
		{
		case WM_NCHITTEST:
			if (!GUI::ShowMenu)
				return HTTRANSPARENT;
			break;
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		default:
			break;
		}

		return DefWindowProcW(hWnd, msg, wParam, lParam);
	}

	bool CreateOverlaySurfaces(UINT width, UINT height)
	{
		SafeRelease(g_RTV);
		SafeRelease(g_OffscreenTex);
		SafeRelease(g_DCompSurface);
		if (!g_Device || !g_DCompDevice || width == 0 || height == 0)
			return false;

		D3D11_TEXTURE2D_DESC texDesc = {};
		texDesc.Width = width;
		texDesc.Height = height;
		texDesc.MipLevels = 1;
		texDesc.ArraySize = 1;
		texDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		texDesc.SampleDesc.Count = 1;
		texDesc.SampleDesc.Quality = 0;
		texDesc.Usage = D3D11_USAGE_DEFAULT;
		texDesc.BindFlags = D3D11_BIND_RENDER_TARGET;

		HRESULT hr = g_Device->CreateTexture2D(&texDesc, nullptr, &g_OffscreenTex);
		if (FAILED(hr) || !g_OffscreenTex)
		{
			DX12::Log("[Overlay] CreateTexture2D(%ux%u) failed hr=0x%08lX", width, height, hr);
			return false;
		}

		hr = g_Device->CreateRenderTargetView(g_OffscreenTex, nullptr, &g_RTV);
		if (FAILED(hr) || !g_RTV)
		{
			DX12::Log("[Overlay] CreateRenderTargetView failed hr=0x%08lX", hr);
			return false;
		}

		hr = g_DCompDevice->CreateSurface(
			width, height,
			DXGI_FORMAT_B8G8R8A8_UNORM,
			DXGI_ALPHA_MODE_PREMULTIPLIED,
			&g_DCompSurface);
		if (FAILED(hr) || !g_DCompSurface)
		{
			DX12::Log("[Overlay] CreateSurface(%ux%u) failed hr=0x%08lX", width, height, hr);
			return false;
		}

		if (g_DCompVisual)
			g_DCompVisual->SetContent(g_DCompSurface);

		return true;
	}

	bool ResizeOverlayBuffers(UINT newW, UINT newH)
	{
		if (newW == 0 || newH == 0)
			return false;

		if (!CreateOverlaySurfaces(newW, newH))
			return false;

		g_Width = newW;
		g_Height = newH;
		g_OverlaySizeW.store(static_cast<float>(newW), std::memory_order_relaxed);
		g_OverlaySizeH.store(static_cast<float>(newH), std::memory_order_relaxed);
		Engine::sd.BufferDesc.Width = newW;
		Engine::sd.BufferDesc.Height = newH;

		if (ImGui::GetCurrentContext())
			ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(newW), static_cast<float>(newH));

		if (g_DCompDevice)
			g_DCompDevice->Commit();

		return true;
	}

	void ApplyClickThrough(bool interactive)
	{
		if (!g_OverlayHwnd)
			return;

		LONG_PTR exStyle = GetWindowLongPtrW(g_OverlayHwnd, GWL_EXSTYLE);
		if (interactive)
		{
			exStyle &= ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
		}
		else
		{
			exStyle |= (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
		}
		SetWindowLongPtrW(g_OverlayHwnd, GWL_EXSTYLE, exStyle);
		SetWindowPos(
			g_OverlayHwnd,
			HWND_TOPMOST,
			0, 0, 0, 0,
			SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED | (interactive ? 0 : SWP_NOACTIVATE));

		if (interactive)
		{
			SetForegroundWindow(g_OverlayHwnd);
		}
		else if (g_GameHwnd && IsWindow(g_GameHwnd))
		{
			SetForegroundWindow(g_GameHwnd);
		}
	}

	void DestroyOverlayResources()
	{
		if (ImGui::GetCurrentContext())
		{
			ImGuiIO& io = ImGui::GetIO();
			if (io.BackendRendererUserData != nullptr)
				ImGui_ImplDX11_Shutdown();
			if (io.BackendPlatformUserData != nullptr)
				ImGui_ImplWin32_Shutdown();
			ImGui::DestroyContext();
		}

		SafeRelease(g_RTV);
		SafeRelease(g_OffscreenTex);
		SafeRelease(g_DCompSurface);
		SafeRelease(g_DCompVisual);
		SafeRelease(g_DCompTarget);
		SafeRelease(g_DCompDevice);
		SafeRelease(g_Context);
		SafeRelease(g_Device);

		if (g_OverlayHwnd)
		{
			DestroyWindow(g_OverlayHwnd);
			g_OverlayHwnd = nullptr;
		}
		if (g_ClassRegistered && g_ModuleInstance)
		{
			UnregisterClassW(kOverlayClassName, g_ModuleInstance);
			g_ClassRegistered = false;
		}

		g_OverlayVisible = false;
		g_MenuInteractive = false;
		g_Width = 0;
		g_Height = 0;
	}

	bool CreateOverlayWindowAndDevice(HMODULE hModule)
	{
		const ULONGLONG tStart = GetTickCount64();
		g_ModuleInstance = hModule ? hModule : GetModuleHandleW(nullptr);

		for (int i = 0; i < 100 && !g_StopRequested.load(); ++i)
		{
			g_GameHwnd = FindGameWindow();
			if (g_GameHwnd)
				break;
			Sleep(100);
		}
		const ULONGLONG tFindWnd = GetTickCount64();
		if (!g_GameHwnd)
		{
			DX12::Log("[Overlay] failed to find game window");
			return false;
		}

		if (!GetGameClientRectScreen(g_GameHwnd, g_PosX, g_PosY, g_Width, g_Height))
		{
			g_PosX = 0;
			g_PosY = 0;
			g_Width = 1280;
			g_Height = 720;
		}

		// Create private D3D11 device + composition swapchain BEFORE creating the Win32 window,
		// so the overlay HWND never sits un-pumped during driver initialization (no busy cursor).
		const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
		D3D_FEATURE_LEVEL createdLevel = D3D_FEATURE_LEVEL_11_0;
		const char* driverName = "HARDWARE";
		HRESULT hr = D3D11CreateDevice(
			nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
			D3D11_CREATE_DEVICE_BGRA_SUPPORT,
			levels, _countof(levels), D3D11_SDK_VERSION,
			&g_Device, &createdLevel, &g_Context);
		if (FAILED(hr) || !g_Device || !g_Context)
		{
			DX12::Log("[Overlay] D3D11 hardware device failed hr=0x%08lX, trying WARP", hr);
			SafeRelease(g_Context);
			SafeRelease(g_Device);
			driverName = "WARP";
			hr = D3D11CreateDevice(
				nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
				D3D11_CREATE_DEVICE_BGRA_SUPPORT,
				levels, _countof(levels), D3D11_SDK_VERSION,
				&g_Device, &createdLevel, &g_Context);
			if (FAILED(hr) || !g_Device || !g_Context)
			{
				DX12::Log("[Overlay] D3D11 WARP device failed hr=0x%08lX", hr);
				return false;
			}
		}

		IDXGIDevice* dxgiDevice = nullptr;
		hr = g_Device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice));
		if (FAILED(hr) || !dxgiDevice)
		{
			DX12::Log("[Overlay] QueryInterface IDXGIDevice failed hr=0x%08lX", hr);
			return false;
		}

		hr = DCompositionCreateDevice(dxgiDevice, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&g_DCompDevice));
		dxgiDevice->Release();
		if (FAILED(hr) || !g_DCompDevice)
		{
			DX12::Log("[Overlay] DCompositionCreateDevice failed hr=0x%08lX", hr);
			return false;
		}

		hr = g_DCompDevice->CreateVisual(&g_DCompVisual);
		if (FAILED(hr) || !g_DCompVisual)
		{
			DX12::Log("[Overlay] CreateVisual failed hr=0x%08lX", hr);
			return false;
		}

		if (!CreateOverlaySurfaces(g_Width, g_Height))
			return false;
		const ULONGLONG tD3D11 = GetTickCount64();

		// Now register and create the overlay window and immediately bind DirectComposition.
		WNDCLASSEXW wc = {};
		wc.cbSize = sizeof(wc);
		wc.lpfnWndProc = OverlayWndProc;
		wc.hInstance = g_ModuleInstance;
		wc.lpszClassName = kOverlayClassName;
		wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
		if (!RegisterClassExW(&wc))
		{
			const DWORD err = GetLastError();
			if (err != ERROR_CLASS_ALREADY_EXISTS)
			{
				DX12::Log("[Overlay] RegisterClassExW failed err=%lu", err);
				return false;
			}
		}
		g_ClassRegistered = true;

		const DWORD exStyle =
			WS_EX_TOPMOST |
			WS_EX_TOOLWINDOW |
			WS_EX_NOREDIRECTIONBITMAP |
			WS_EX_LAYERED |
			WS_EX_TRANSPARENT |
			WS_EX_NOACTIVATE;

		g_OverlayHwnd = CreateWindowExW(
			exStyle,
			kOverlayClassName,
			kOverlayWindowTitle,
			WS_POPUP,
			g_PosX, g_PosY, static_cast<int>(g_Width), static_cast<int>(g_Height),
			nullptr, nullptr, g_ModuleInstance, nullptr);

		if (!g_OverlayHwnd)
		{
			DX12::Log("[Overlay] CreateWindowExW failed err=%lu", GetLastError());
			return false;
		}

		SetLayeredWindowAttributes(g_OverlayHwnd, 0, 255, LWA_ALPHA);

		hr = g_DCompDevice->CreateTargetForHwnd(g_OverlayHwnd, TRUE, &g_DCompTarget);
		if (FAILED(hr) || !g_DCompTarget)
		{
			DX12::Log("[Overlay] CreateTargetForHwnd failed hr=0x%08lX", hr);
			return false;
		}

		g_DCompTarget->SetRoot(g_DCompVisual);
		hr = g_DCompDevice->Commit();
		if (FAILED(hr))
		{
			DX12::Log("[Overlay] DComposition Commit failed hr=0x%08lX", hr);
			return false;
		}
		const ULONGLONG tDComp = GetTickCount64();

		Engine::sd.BufferDesc.Width = g_Width;
		Engine::sd.BufferDesc.Height = g_Height;
		Engine::sd.OutputWindow = g_OverlayHwnd;
		g_OverlaySizeW.store(static_cast<float>(g_Width), std::memory_order_relaxed);
		g_OverlaySizeH.store(static_cast<float>(g_Height), std::memory_order_relaxed);

		if (!Engine::InitImGuiCommon(g_OverlayHwnd, g_GameHwnd))
		{
			DX12::Log("[Overlay] InitImGuiCommon failed");
			return false;
		}

		if (!ImGui_ImplDX11_Init(g_Device, g_Context))
		{
			DX12::Log("[Overlay] ImGui_ImplDX11_Init failed");
			return false;
		}

		ImGui_ImplDX11_CreateDeviceObjects();
		const ULONGLONG tImgui = GetTickCount64();

		DX12::Log("[Overlay] ready driver=%s gameHwnd=%p overlayHwnd=%p rect=(%d,%d %ux%u) findWndMs=%llu d3d11Ms=%llu dcompMs=%llu imguiMs=%llu",
			driverName, (void*)g_GameHwnd, (void*)g_OverlayHwnd, g_PosX, g_PosY, g_Width, g_Height,
			tFindWnd - tStart, tD3D11 - tFindWnd, tDComp - tD3D11, tImgui - tDComp);
		return true;
	}

	void RenderThreadMain(HMODULE hModule)
	{
		g_OverlayThreadId.store(GetCurrentThreadId(), std::memory_order_release);
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		const bool ok = CreateOverlayWindowAndDevice(hModule);
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
		g_InitSucceeded.store(ok, std::memory_order_release);
		g_InitDone.store(true, std::memory_order_release);

		if (!ok)
		{
			DestroyOverlayResources();
			g_OverlaySizeW.store(0.0f, std::memory_order_relaxed);
			g_OverlaySizeH.store(0.0f, std::memory_order_relaxed);
			g_OverlayThreadId.store(0, std::memory_order_release);
			g_Running.store(false, std::memory_order_release);
			return;
		}

		bool deleteWasDown = false;
		bool endWasDown = false;

		while (!g_StopRequested.load(std::memory_order_acquire) && !g_Unloading.load(std::memory_order_acquire) && !Cleaning.load(std::memory_order_acquire))
		{
			MSG msg;
			while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
			{
				if (msg.message == WM_QUIT)
				{
					g_StopRequested.store(true, std::memory_order_release);
					break;
				}
				TranslateMessage(&msg);
				DispatchMessageW(&msg);
			}
			if (g_StopRequested.load(std::memory_order_acquire) || g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
				break;

			if (!g_GameHwnd || !IsWindow(g_GameHwnd))
			{
				g_GameHwnd = FindGameWindow();
				if (!g_GameHwnd)
				{
					if (g_OverlayVisible)
					{
						ShowWindow(g_OverlayHwnd, SW_HIDE);
						g_OverlayVisible = false;
					}
					Sleep(100);
					continue;
				}
			}

			HWND fg = GetForegroundWindow();
			const bool bAppActive = (fg == g_GameHwnd || fg == g_OverlayHwnd);
			const bool bMinimized = (IsIconic(g_GameHwnd) != FALSE);

			int x = 0, y = 0;
			UINT w = 0, h = 0;
			const bool bHasRect = GetGameClientRectScreen(g_GameHwnd, x, y, w, h);

			if (!bAppActive || bMinimized || !bHasRect)
			{
			GUI::AbortKeybindCapture();
				deleteWasDown = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
				endWasDown = (GetAsyncKeyState(VK_END) & 0x8000) != 0;
				if (g_OverlayVisible)
				{
					ShowWindow(g_OverlayHwnd, SW_HIDE);
					g_OverlayVisible = false;
				}
				Sleep(16);
				continue;
			}

			if (!g_OverlayVisible)
			{
				SetWindowPos(g_OverlayHwnd, HWND_TOPMOST, x, y, static_cast<int>(w), static_cast<int>(h), SWP_NOACTIVATE | SWP_SHOWWINDOW);
				g_PosX = x;
				g_PosY = y;
				g_OverlayVisible = true;
			}
			else if (x != g_PosX || y != g_PosY || w != g_Width || h != g_Height)
			{
				g_PosX = x;
				g_PosY = y;
				SetWindowPos(g_OverlayHwnd, HWND_TOPMOST, x, y, static_cast<int>(w), static_cast<int>(h), SWP_NOACTIVATE);
			}

			if (w != g_Width || h != g_Height)
			{
				if (!ResizeOverlayBuffers(w, h))
				{
					Sleep(16);
					continue;
				}
			}

			const bool deleteIsDown = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
			if (deleteIsDown && !deleteWasDown && !GUI::IsCapturingKeybind())
			{
				GUI::ShowMenu = !GUI::ShowMenu;
				if (!GUI::ShowMenu && MiscSettings.ShouldAutoSave && SettingsLoaded)
					ConfigManager::SaveSettings();
			}
			deleteWasDown = deleteIsDown;

			const bool endIsDown = (GetAsyncKeyState(VK_END) & 0x8000) != 0;
			if (endIsDown && !endWasDown)
			{
				g_Unloading.store(true, std::memory_order_release);
				break;
			}
			endWasDown = endIsDown;

			if (GUI::ShowMenu != g_MenuInteractive)
			{
				g_MenuInteractive = GUI::ShowMenu;
				ApplyClickThrough(g_MenuInteractive);
			}

			if (!g_RTV || !g_OffscreenTex || !g_DCompSurface || !g_DCompDevice || !g_Context)
			{
				Sleep(16);
				continue;
			}

			ImGui::GetIO().DisplaySize = ImVec2(static_cast<float>(g_Width), static_cast<float>(g_Height));
			g_OverlaySizeW.store(static_cast<float>(g_Width), std::memory_order_relaxed);
			g_OverlaySizeH.store(static_cast<float>(g_Height), std::memory_order_relaxed);
			GVars.ScreenSize = ImGui::GetIO().DisplaySize;

			ImGui_ImplDX11_NewFrame();
			ImGui_ImplWin32_NewFrame();
			ImGui::NewFrame();

			if (g_OnFrame)
				g_OnFrame();

			ImGui::Render();

			const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			g_Context->OMSetRenderTargets(1, &g_RTV, nullptr);

			D3D11_VIEWPORT vp = {};
			vp.TopLeftX = 0.0f;
			vp.TopLeftY = 0.0f;
			vp.Width = static_cast<float>(g_Width);
			vp.Height = static_cast<float>(g_Height);
			vp.MinDepth = 0.0f;
			vp.MaxDepth = 1.0f;
			g_Context->RSSetViewports(1, &vp);

			g_Context->ClearRenderTargetView(g_RTV, clearColor);
			ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

			ID3D11Texture2D* dcompTex = nullptr;
			POINT offset = {};
			const HRESULT drawHr = g_DCompSurface->BeginDraw(
				nullptr, __uuidof(ID3D11Texture2D),
				reinterpret_cast<void**>(&dcompTex), &offset);
			if (SUCCEEDED(drawHr) && dcompTex)
			{
				D3D11_BOX srcBox = { 0, 0, 0, g_Width, g_Height, 1 };
				g_Context->CopySubresourceRegion(
					dcompTex, 0,
					static_cast<UINT>(offset.x), static_cast<UINT>(offset.y), 0,
					g_OffscreenTex, 0, &srcBox);
				dcompTex->Release();
				g_DCompSurface->EndDraw();
				g_DCompDevice->Commit();
			}
			else
			{
				DX12::Log("[Overlay] BeginDraw failed hr=0x%08lX", drawHr);
				Sleep(16);
			}
			DwmFlush();
		}

		DestroyOverlayResources();
		g_OverlaySizeW.store(0.0f, std::memory_order_relaxed);
		g_OverlaySizeH.store(0.0f, std::memory_order_relaxed);
		g_OverlayThreadId.store(0, std::memory_order_release);
		g_Running.store(false, std::memory_order_release);
		DX12::Log("[Overlay] shutdown complete");
	}
}

bool OverlayWindow::Start(HMODULE hModule, std::function<void()> onFrame)
{
	if (g_Running.load(std::memory_order_acquire))
		return true;

	g_OnFrame = std::move(onFrame);
	g_StopRequested.store(false, std::memory_order_release);
	g_InitDone.store(false, std::memory_order_release);
	g_InitSucceeded.store(false, std::memory_order_release);
	g_Running.store(true, std::memory_order_release);

	g_Thread = std::thread(RenderThreadMain, hModule);
	return true;
}

void OverlayWindow::Stop()
{
	g_StopRequested.store(true, std::memory_order_release);
	if (g_Thread.joinable())
		g_Thread.join();
	g_OnFrame = nullptr;
}

bool OverlayWindow::HasFailed()
{
	return g_InitDone.load(std::memory_order_acquire) && !g_InitSucceeded.load(std::memory_order_acquire);
}

bool OverlayWindow::IsOverlayThread()
{
	const DWORD tid = g_OverlayThreadId.load(std::memory_order_acquire);
	return tid != 0 && GetCurrentThreadId() == tid;
}

void OverlayWindow::GetOverlaySize(float& outW, float& outH)
{
	outW = g_OverlaySizeW.load(std::memory_order_relaxed);
	outH = g_OverlaySizeH.load(std::memory_order_relaxed);
}
