#include "pch.h"
#include "Engine.h"
#include "DX12Backend.hpp"
#include "GUI/Menu.h"
#include "Config/ConfigManager.h"

extern bool init;
extern int Frames;
extern bool SettingsLoaded;
extern bool menu_key_pressed;
extern std::atomic<int> g_PresentCount;
extern std::atomic<int> g_ResizeCount;
extern std::atomic<int> g_WndProcCount;
extern std::atomic<int> g_ProcessEventCount;
extern std::atomic<int> g_LobbyFiringRangeHookCount;
extern std::atomic<int> g_SteamNameHookCount;
extern std::atomic<bool> Cleaning;
extern std::atomic<bool> Resizing;
extern WNDPROC oWndProc;
extern HWND g_hWnd;

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace
{
	double QpcSeconds()
	{
		static double Frequency = 0.0;
		if (Frequency == 0.0)
		{
			LARGE_INTEGER F;
			QueryPerformanceFrequency(&F);
			Frequency = static_cast<double>(F.QuadPart);
		}

		LARGE_INTEGER C;
		QueryPerformanceCounter(&C);
		return static_cast<double>(C.QuadPart) / Frequency;
	}
	struct AtomicScope
	{
		std::atomic<int>& Counter;
		explicit AtomicScope(std::atomic<int>& c) : Counter(c) { Counter.fetch_add(1); }
		~AtomicScope() { Counter.fetch_sub(1); }
	};

	struct FrameTiming
	{
		double T1 = 0.0;
		double T2 = 0.0;
		double T3 = 0.0;
		double Esp = 0.0;
	};

	void LogLoadingDiag(const char* Reason)
	{
		UWorld* W = GVars.World;
		auto SafeObjClass = [](UObject* Obj) -> std::string
		{
			if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable || !Obj->Class || IsBadReadPtr(Obj->Class, sizeof(void*)))
				return "none";
			return Obj->Class->GetName();
		};
		auto SafeObjName = [](UObject* Obj) -> std::string
		{
			if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable)
				return "none";
			return Obj->GetName();
		};

		const bool bValidWorld = (W && !IsBadReadPtr(W, sizeof(void*)) && W->VTable);
		AGameModeBase* GM = bValidWorld ? W->AuthorityGameMode : nullptr;
		UGameInstance* GI = bValidWorld ? W->OwningGameInstance : nullptr;
		UNetDriver* ND = bValidWorld ? W->NetDriver : nullptr;
		ULevel* PendingVis = bValidWorld ? W->CurrentLevelPendingVisibility : nullptr;
		ULevel* PendingInvis = bValidWorld ? W->CurrentLevelPendingInvisibility : nullptr;
		const int32 NumLevels = bValidWorld ? W->Levels.Num() : -1;
		const int32 NumActors = (GVars.Level && !IsBadReadPtr(GVars.Level, sizeof(void*)) && GVars.Level->VTable) ? GVars.Level->Actors.Num() : -1;

		DX12::Log("[LoadingDiag:%s] world=%p (%s) gm=%p (%s) gs=%p (%s) gi=%p (%s) netDriver=%p pendVis=%p pendInvis=%p levels=%d actors=%d",
			Reason ? Reason : "unknown",
			(void*)W, SafeObjName(W).c_str(),
			(void*)GM, SafeObjClass(GM).c_str(),
			(void*)GVars.GameState, SafeObjClass(GVars.GameState).c_str(),
			(void*)GI, SafeObjClass(GI).c_str(),
			(void*)ND, (void*)PendingVis, (void*)PendingInvis,
			NumLevels, NumActors);

		if (GVars.Level && !IsBadReadPtr(GVars.Level, sizeof(void*)) && GVars.Level->VTable && NumActors > 0 && NumActors < 4096)
		{
			const int32 Limit = (NumActors < 32) ? NumActors : 32;
			for (int32 i = 0; i < Limit; ++i)
			{
				AActor* A = GVars.Level->Actors[i];
				DX12::Log("[LoadingDiag] actor[%d]=%p (%s : %s)", i, (void*)A, SafeObjClass(A).c_str(), SafeObjName(A).c_str());
			}
		}
	}

	void RunFrameCheats(int TraceFrame, bool bTrace, bool bPaused, FrameTiming& Timing)
	{
		if (bPaused)
			return;

		const int AimbotKeyValue = static_cast<int>(AimbotSettings.AimbotKey);
		const bool bAimbotKeyValid = AimbotKeyValue > static_cast<int>(ImGuiKey_None) && AimbotKeyValue < static_cast<int>(ImGuiKey_NamedKey_END);
		AimbotKeyDown = bAimbotKeyValid ? ImGui::IsKeyDown(AimbotSettings.AimbotKey) : true;

		if (CVars.RenderOptions) Cheats::RenderEnabledOptions();
		if (CVars.ListPlayers) Cheats::ListPlayers();

		if (GVars.World && GVars.World->K2_GetWorldSettings())
			GVars.World->K2_GetWorldSettings()->TimeDilation = CVars.BulletTime ? 0.3f : 1.0f;

		if (CVars.ESP)
		{
			const double EspStart = QpcSeconds();
			Cheats::RenderESP();
			Timing.Esp = QpcSeconds() - EspStart;
			if (bTrace) DX12::Log("[frame %d] esp done", TraceFrame);
		}

		if (CVars.SilentAim && GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			if (SilentAimSettings.DrawFOV)
				Utils::DrawFOV(SilentAimSettings.MaxFOV, SilentAimSettings.FOVThickness);

			if (SilentAimSettings.DrawArrow)
			{
				AActor* TargetActor = Utils::GetBestTarget(GVars.PlayerController, SilentAimSettings.TargetCivilians, SilentAimSettings.TargetArrested, SilentAimSettings.TargetSurrendered, SilentAimSettings.TargetDead, SilentAimSettings.MaxFOV, SilentAimSettings.RequiresLOS, TextVars.SilentAimBone, SilentAimSettings.TargetAll, SilentAimSettings.ExcludeTargetSuspects);

				if (TargetActor && Utils::IsValidActor(TargetActor))
				{
					AReadyOrNotCharacter* TargetChar = reinterpret_cast<AReadyOrNotCharacter*>(TargetActor);
					if (TargetChar->Mesh)
					{
						std::wstring WideString = UtfN::StringToWString(TextVars.SilentAimBone);
						FName BoneName = UKismetStringLibrary::Conv_StringToName(WideString.c_str());
						FVector TargetLocation = TargetChar->Mesh->GetBoneTransform(BoneName, ERelativeTransformSpace::RTS_World).Translation;

						Utils::DrawSnapLine(TargetLocation, SilentAimSettings.ArrowThickness);
					}
				}
			}
		}

		if (CVars.Reticle) Cheats::DrawReticle();
		if (CVars.Aimbot) Cheats::Aimbot();
		if (CVars.TriggerBot) Cheats::TriggerBot();
		if (CVars.SpeedEnabled) Cheats::SetPlayerSpeed();
		if (CVars.InfAmmo) Cheats::ToggleInfAmmo();
		if (CVars.LobbyWeapons) Cheats::UpdateLobbyWeapons();
		Cheats::UpdateNonLethalBullets();
		Cheats::UpdateCustomPlayerName();
	}

	void RunFrameLogic(int TraceFrame, bool bTrace, bool& OutSkipRender, FrameTiming& Timing)
	{
		OutSkipRender = false;

		GVars.AutoSetVariables();
		if (GVars.World && GVars.World->VTable)
		{
			Cheats::EnsureDrawHUDNameCached();
			if (CVars.ForceOfficialScore)
				Cheats::UpdateOfficialScore();
		}
		Timing.T1 = QpcSeconds();

		static UWorld* LastWorld = nullptr;
		static bool LastLoading = false;
		static uint64_t LoadingStartMs = 0;
		static bool LoadingDiagLogged = false;
		static UWorld* GraceWorld = nullptr;
		static int GraceFramesLeft = 0;
		static bool GraceInitialized = false;

		if (Engine::bD3D12)
		{
			if (GVars.World != LastWorld)
			{
				Cheats::ClearPendingWorldQueues();
				DX12::Log("[frame %d] world=%p (%s) persistent=%p gamestate=%p", TraceFrame, (void*)GVars.World, GVars.World ? GVars.World->GetName().c_str() : "null", (void*)GVars.Level, (void*)GVars.GameState);
				LastWorld = GVars.World;
				if (Utils::bIsLoading.load())
				{
					LoadingStartMs = GetTickCount64();
					LoadingDiagLogged = false;
				}
			}

			const bool bCurLoading = Utils::bIsLoading.load();
			if (bCurLoading != LastLoading)
			{
				DX12::Log("[frame %d] loading=%d", TraceFrame, (int)bCurLoading);
				LastLoading = bCurLoading;
				LoadingStartMs = bCurLoading ? GetTickCount64() : 0;
				LoadingDiagLogged = false;
			}

			if (bCurLoading && !LoadingDiagLogged && LoadingStartMs != 0 && (GetTickCount64() - LoadingStartMs) >= 6000)
			{
				LoadingDiagLogged = true;
				LogLoadingDiag("6s");
			}

			if (!GraceInitialized)
			{
				GraceWorld = GVars.World;
				GraceInitialized = true;
			}
			else if (GVars.World != GraceWorld)
			{
				DX12::Log("[frame %d] world changed (%p -> %p), overlay paused for 120 frames", TraceFrame, (void*)GraceWorld, (void*)GVars.World);
				GraceWorld = GVars.World;
				GraceFramesLeft = 120;
			}

			if (!GVars.World || !GVars.Level || GraceFramesLeft > 0)
			{
				if (GraceFramesLeft > 0) GraceFramesLeft--;
				OutSkipRender = true;
				Timing.T2 = Timing.T1;
				Timing.T3 = Timing.T1;
				return;
			}
		}

		GUI::RenderMenu();
		Timing.T2 = QpcSeconds();
		if (bTrace) DX12::Log("[frame %d] menu done", TraceFrame);

		RunFrameCheats(TraceFrame, bTrace, Utils::bIsLoading, Timing);

		if (GUI::TriggerBotKey != ImGuiKey_None && ImGui::IsKeyPressed(GUI::TriggerBotKey, false))
			CVars.TriggerBot = !CVars.TriggerBot;

		if (GUI::ESPKey != ImGuiKey_None && ImGui::IsKeyPressed(GUI::ESPKey, false))
			CVars.ESP = !CVars.ESP;

		Timing.T3 = QpcSeconds();
		if (bTrace) DX12::Log("[frame %d] cheats done", TraceFrame);
	}

	void RunFrameLogicCppCatch(int TraceFrame, bool bTrace, bool& OutSkipRender, FrameTiming& Timing)
	{
		try
		{
			RunFrameLogic(TraceFrame, bTrace, OutSkipRender, Timing);
		}
		catch (...)
		{
			DX12::Log("[frame %d] C++ exception in frame logic", TraceFrame);
			OutSkipRender = true;
		}
	}

	void SafeRunFrameLogic(int TraceFrame, bool bTrace, bool& OutSkipRender, FrameTiming& Timing)
	{
		__try
		{
			RunFrameLogicCppCatch(TraceFrame, bTrace, OutSkipRender, Timing);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] frame logic exception 0x%08X", GetExceptionCode());
			OutSkipRender = true;
		}
	}
}

LRESULT __stdcall WndProc(const HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
	AtomicScope Scope(g_WndProcCount);

	if (!Cleaning.load())
	{
		if (ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam))
			return true;

		if (GUI::ShowMenu) {
			// Block these messages from the game when menu is open
			switch (uMsg) {
				case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
				case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
				case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
				case WM_MOUSEMOVE: case WM_MOUSEWHEEL: case WM_CHAR:
				case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP:
					return true;
			}
		}

		if (uMsg == WM_KEYUP && wParam == VK_END) {
			Cleaning.store(true);
			return TRUE;
		}
	}

	WNDPROC NextProc = oWndProc;
	if (NextProc)
		return CallWindowProc(NextProc, hWnd, uMsg, wParam, lParam);
	return DefWindowProc(hWnd, uMsg, wParam, lParam);
}

HRESULT __stdcall Engine::hkResizeBuffers(IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags)
{
	AtomicScope Scope(g_ResizeCount);

	if (Cleaning.load())
		return Engine::oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);

	Resizing.store(true);
	
	// Wait for any active Present processing to finish with a timeout
	int timeout = 1000; // 1 second max
	while (g_PresentCount.load() > 0 && timeout-- > 0)
		Sleep(1); 

	if (Engine::bD3D12)
	{
		DX12::ResizeBegin();
		const HRESULT hr12 = Engine::oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
		if (SUCCEEDED(hr12))
		{
			pSwapChain->GetDesc(&Engine::sd);
			DX12::ResizeEnd(pSwapChain);
			if (ImGui::GetCurrentContext())
				ImGui::GetIO().DisplaySize = ImVec2((float)Width, (float)Height);
		}
		Resizing.store(false);
		return hr12;
	}

	if (Engine::pRenderTargetView) {
		Engine::pRenderTargetView->Release();
		Engine::pRenderTargetView = nullptr;
	}

	if (ImGui::GetCurrentContext())
		ImGui_ImplDX11_InvalidateDeviceObjects();

	HRESULT hr = Engine::oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);

	if (SUCCEEDED(hr))
	{
		pSwapChain->GetDesc(&Engine::sd);

		ID3D11Texture2D* pBackBuffer = nullptr;
		if (SUCCEEDED(pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&pBackBuffer))) {
			Engine::pDevice->CreateRenderTargetView(pBackBuffer, nullptr, &Engine::pRenderTargetView);
			pBackBuffer->Release();
		}

		if (ImGui::GetCurrentContext())
		{
			ImGui_ImplDX11_CreateDeviceObjects();
			ImGui::GetIO().DisplaySize = ImVec2((float)Width, (float)Height);
		}
	}

	Resizing.store(false);
	return hr;
}

static void UnhookResizeBuffers()
{
	// ResizeBuffers is hooked via MinHook; MH_DisableHook(MH_ALL_HOOKS) restores it.
}

static std::atomic<bool> g_InsidePresent{ false };
static std::atomic<uint64_t> g_PresentTotalCalls{ 0 };
static std::atomic<uint64_t> g_Present1TotalCalls{ 0 };

static void RunPresentOverlay(IDXGISwapChain* SwapChain, const char* EntryTag)
{
	static bool platformReady = false;
	static int callCount = 0;

	if (!init)
	{
		++callCount;

		SwapChain->GetDesc(&Engine::sd);
		HWND hwnd = Engine::sd.OutputWindow;

		ID3D11Device* Device11 = nullptr;
		const bool bD3D11 = SUCCEEDED(SwapChain->GetDevice(__uuidof(ID3D11Device), (void**)&Device11)) && Device11 != nullptr;

		static bool FirstPresentLogged = false;
		if (!FirstPresentLogged)
		{
			FirstPresentLogged = true;
			void** scVtbl = *reinterpret_cast<void***>(SwapChain);
			void* scVtbl8 = scVtbl ? scVtbl[8] : nullptr;
			DX12::Log("[Init] first %s SwapChain=%p scVtbl8=%p hwnd=%p bD3D11=%d", EntryTag, (void*)SwapChain, scVtbl8, (void*)hwnd, (int)bD3D11);
		}

		if (bD3D11)
		{
			Engine::pDevice = Device11;
			Engine::pSwapChain = SwapChain;
			Engine::pDevice->GetImmediateContext(&Engine::pContext);
			Engine::HookResizeBuffers();

			if (Engine::InitImGui(hwnd))
			{
				Engine::bD3D12 = false;
				if (hwnd) {
					g_hWnd = hwnd;
					oWndProc = (WNDPROC)SetWindowLongPtr(hwnd, GWLP_WNDPROC, (LONG_PTR)WndProc);
				}
				init = true;
			}
		}
		else
		{
			if (!platformReady)
			{
				platformReady = Engine::InitImGuiCommon(hwnd);
				DX12::Log("[Init] InitImGuiCommon result=%d", (int)platformReady);
			}

			if (platformReady && DX12::SafeInit(hwnd, SwapChain))
			{
				Engine::bD3D12 = true;
				Engine::pSwapChain = SwapChain;
				Engine::HookResizeBuffers();

				if (hwnd) {
					g_hWnd = hwnd;
					oWndProc = (WNDPROC)SetWindowLongPtr(hwnd, GWLP_WNDPROC, (LONG_PTR)WndProc);
				}
				init = true;
			}
		}

		if (!init && (callCount == 1 || callCount == 2 || callCount == 5 || callCount == 15))
		{
			DX12::Log("[Init] %s call=%d init=%d platform=%d dx12Active=%d",
				EntryTag, callCount, (int)init, (int)platformReady, (int)DX12::IsActive());
		}
	}

	const bool bBackendReady = Engine::bD3D12 ? DX12::IsActive() : (Engine::pRenderTargetView != nullptr);

	if (!init || !ImGui::GetCurrentContext() || !bBackendReady)
		return;

	// Update display size
	ImGui::GetIO().DisplaySize = ImVec2((float)Engine::sd.BufferDesc.Width, (float)Engine::sd.BufferDesc.Height);
	GVars.ScreenSize = ImGui::GetIO().DisplaySize;

	// Robust Input Handling
	static bool menu_key_was_down = false;
	bool menu_key_is_down = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
	if (menu_key_is_down && !menu_key_was_down)
	{
		GUI::ShowMenu = !GUI::ShowMenu;
		ImGui::GetIO().MouseDrawCursor = GUI::ShowMenu;

		if (!GUI::ShowMenu && MiscSettings.ShouldAutoSave && SettingsLoaded)
			ConfigManager::SaveSettings();
	}
	menu_key_was_down = menu_key_is_down;

	if (Frames > 0 && Frames % 3000 == 0 && MiscSettings.ShouldAutoSave && SettingsLoaded)
	{
		ConfigManager::SaveSettings();
	}
	Frames++;

	if (Engine::bD3D12) DX12::NewFrame();
	else ImGui_ImplDX11_NewFrame();
	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();

	static int TraceFrame = 0;
	const bool bTrace = Engine::bD3D12 && (TraceFrame < 8);
	if (bTrace) DX12::Log("[frame %d] frame begin", TraceFrame);

	const double PerfT0 = QpcSeconds();
	FrameTiming Timing{ PerfT0, PerfT0, PerfT0, 0.0 };
	bool bSkipRender = false;

	SafeRunFrameLogic(TraceFrame, bTrace, bSkipRender, Timing);

	const double PerfT1 = Timing.T1;
	const double PerfT2 = Timing.T2;
	const double PerfT3 = Timing.T3;
	const double PerfEsp = Timing.Esp;

	if (bSkipRender)
	{
		ImGui::EndFrame();
		return;
	}

	ImGui::Render();
	const double PerfT4 = QpcSeconds();
	if (bTrace) DX12::Log("[frame %d] draw data=%p", TraceFrame, (void*)ImGui::GetDrawData());

	if (Engine::bD3D12) {
		DX12::SafeRender(SwapChain);
		if (bTrace) DX12::Log("[frame %d] rendered", TraceFrame);
	}
	else if (Engine::pRenderTargetView) {
		Engine::pContext->OMSetRenderTargets(1, &Engine::pRenderTargetView, nullptr);
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
	}
	const double PerfT5 = QpcSeconds();

	{
		static double Acc[6] = {};
		static int PerfFrames = 0;

		Acc[0] += PerfT1 - PerfT0;
		Acc[1] += PerfT2 - PerfT1;
		Acc[2] += PerfEsp;
		Acc[3] += (PerfT3 - PerfT2) - PerfEsp;
		Acc[4] += PerfT4 - PerfT3;
		Acc[5] += PerfT5 - PerfT4;

		if (++PerfFrames >= 1800)
		{
			const double Scale = 1000.0 / PerfFrames;
			DX12::Log("[perf] vars=%.2fms menu=%.2fms esp=%.2fms cheats=%.2fms imgui=%.2fms submit=%.2fms total=%.2fms actors=%zu",
				Acc[0] * Scale, Acc[1] * Scale, Acc[2] * Scale, Acc[3] * Scale, Acc[4] * Scale, Acc[5] * Scale,
				(Acc[0] + Acc[1] + Acc[2] + Acc[3] + Acc[4] + Acc[5]) * Scale,
				Utils::GetActorsSnapshot().size());

			for (double& Value : Acc) Value = 0.0;
			PerfFrames = 0;
		}
	}

	TraceFrame++;
}

HRESULT __stdcall Engine::hkPresent(IDXGISwapChain* SwapChain, UINT SyncInterval, UINT Flags)
{
	g_PresentTotalCalls.fetch_add(1, std::memory_order_relaxed);
	AtomicScope PresentScope(g_PresentCount);

	if (Cleaning.load() || Resizing.load())
		return Engine::oPresent(SwapChain, SyncInterval, Flags);

	if (g_InsidePresent.exchange(true))
	{
		static bool LoggedSkip = false;
		if (!init && !LoggedSkip)
		{
			LoggedSkip = true;
			DX12::Log("[Init] hkPresent skipped: g_InsidePresent already true");
		}
		return Engine::oPresent(SwapChain, SyncInterval, Flags);
	}

	RunPresentOverlay(SwapChain, "hkPresent");

	g_InsidePresent.store(false);
	return Engine::oPresent(SwapChain, SyncInterval, Flags);
}

HRESULT __stdcall Engine::hkPresent1(IDXGISwapChain1* SwapChain, UINT SyncInterval, UINT PresentFlags, const DXGI_PRESENT_PARAMETERS* PresentParameters)
{
	g_Present1TotalCalls.fetch_add(1, std::memory_order_relaxed);
	AtomicScope PresentScope(g_PresentCount);

	if (Cleaning.load() || Resizing.load())
		return Engine::oPresent1(SwapChain, SyncInterval, PresentFlags, PresentParameters);

	if (g_InsidePresent.exchange(true))
	{
		static bool LoggedSkip1 = false;
		if (!init && !LoggedSkip1)
		{
			LoggedSkip1 = true;
			DX12::Log("[Init] hkPresent1 skipped: g_InsidePresent already true");
		}
		return Engine::oPresent1(SwapChain, SyncInterval, PresentFlags, PresentParameters);
	}

	RunPresentOverlay(SwapChain, "hkPresent1");

	g_InsidePresent.store(false);
	return Engine::oPresent1(SwapChain, SyncInterval, PresentFlags, PresentParameters);
}



static HANDLE g_UnloadEvent = nullptr;

static void Cleanup(HMODULE hModule)
{
	DX12::Log("[Cleanup] start (hModule=%p)", (void*)hModule);
	if (Utils::bIsLoading.load())
		LogLoadingDiag("cleanup");

	bool bCanUnloadModule = (hModule != nullptr);

	// Reset BulletTime safely on the UE GameThread before setting Cleaning/disabling hooks
	if (CVars.BulletTime)
	{
		CVars.BulletTime = false;
		if (!Utils::bIsLoading)
		{
			Cheats::EnqueueGameThreadAction([]()
			{
				if (!Utils::bIsLoading && GVars.World && GVars.World->VTable && GVars.World->K2_GetWorldSettings())
					GVars.World->K2_GetWorldSettings()->TimeDilation = 1.0f;
			});
			Sleep(50);
		}
	}

	GUI::ShowMenu = false;
	Cleaning.store(true);
	Cheats::ClearPendingWorldQueues();

	ConfigManager::SaveSettings();

	CVars.Aimbot = false;
	CVars.ESP = false;
	CVars.SilentAim = false;
	CVars.TriggerBot = false;
	CVars.Reticle = false;
	CVars.SpeedEnabled = false;
	CVars.GodMode = false;
	CVars.InfAmmo = false;
	CVars.ForceOfficialScore = false;
	CVars.LobbyWeapons = false;
	CVars.NonLethalBullets = false;
	CVars.KindGun = false;

	// Restore WndProc only if we are still the top subclass; keep oWndProc valid for passthrough
	if (g_hWnd && oWndProc) {
		if (GetWindowLongPtr(g_hWnd, GWLP_WNDPROC) == (LONG_PTR)WndProc)
		{
			SetWindowLongPtr(g_hWnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
		}
		else
		{
			bCanUnloadModule = false;
			DX12::Log("[Cleanup] WndProc subclassed by another overlay; skipping FreeLibrary for safety");
		}
		g_hWnd = nullptr;
	}

	UnhookResizeBuffers();

	// Disable hooks first, then drain all in-flight hook invocations before removing trampolines.
	MH_DisableHook(MH_ALL_HOOKS);

	auto AreAllHooksDrained = []() -> bool
	{
		return g_PresentCount.load() == 0 &&
			g_ResizeCount.load() == 0 &&
			g_WndProcCount.load() == 0 &&
			g_ProcessEventCount.load() == 0 &&
			g_LobbyFiringRangeHookCount.load() == 0 &&
			g_SteamNameHookCount.load() == 0 &&
			DX12::InFlightCommandLists() == 0;
	};

	for (int attempt = 0; attempt < 2; attempt++)
	{
		int timeout = 120;
		while (!AreAllHooksDrained() && timeout-- > 0)
			Sleep(25);
		Sleep(250);
	}

	if (!AreAllHooksDrained())
	{
		bCanUnloadModule = false;
		DX12::Log("[Cleanup] hooks still in flight (present=%d resize=%d wndproc=%d pe=%d lobby=%d steam=%d exec=%d); skipping FreeLibrary for safety",
			g_PresentCount.load(), g_ResizeCount.load(), g_WndProcCount.load(),
			g_ProcessEventCount.load(), g_LobbyFiringRangeHookCount.load(),
			g_SteamNameHookCount.load(), DX12::InFlightCommandLists());
	}

	if (bCanUnloadModule)
	{
		// Grace period so threads that decremented counters finish returning from hook epilogues.
		Sleep(200);
		if (AreAllHooksDrained())
		{
			const MH_STATUS RemoveStatus = MH_RemoveHook(MH_ALL_HOOKS);
			const MH_STATUS UninitStatus = MH_Uninitialize();
			DX12::Log("[Cleanup] MH_RemoveHook=%d MH_Uninitialize=%d", (int)RemoveStatus, (int)UninitStatus);
		}
		else
		{
			bCanUnloadModule = false;
			DX12::Log("[Cleanup] hooks became active during grace period; skipping FreeLibrary for safety");
		}
	}

	DX12::SafeShutdown();
	if (ImGui::GetCurrentContext()) {
		ImGuiIO& io = ImGui::GetIO();
		if (!Engine::bD3D12 && io.BackendRendererUserData != nullptr)
			ImGui_ImplDX11_Shutdown();
		if (io.BackendPlatformUserData != nullptr)
			ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext();
	}

	if (Engine::pRenderTargetView) {
		Engine::pRenderTargetView->Release();
		Engine::pRenderTargetView = nullptr;
	}
	if (Engine::pContext) {
		Engine::pContext->Release();
		Engine::pContext = nullptr;
	}
	if (Engine::pDevice) {
		Engine::pDevice->Release();
		Engine::pDevice = nullptr;
	}
	Engine::pSwapChain = nullptr;

	if (g_UnloadEvent)
	{
		CloseHandle(g_UnloadEvent);
		g_UnloadEvent = nullptr;
	}

	std::cout << "Cleaning up...\n";

	// Clean up console
	FILE* NullStream = nullptr;
	freopen_s(&NullStream, "NUL", "w", stdout);
	FreeConsole();

	if (bCanUnloadModule)
	{
		DX12::Log("[Cleanup] complete, calling FreeLibraryAndExitThread");
		FreeLibraryAndExitThread(hModule, 0);
	}

	HMODULE PinnedModule = nullptr;
	GetModuleHandleExW(
		GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
		reinterpret_cast<LPCWSTR>(hModule),
		&PinnedModule);
	DX12::Log("[Cleanup] complete (module kept pinned for safety)");
}

DWORD MainThread(HMODULE hModule)
{
	AllocConsole();
	FILE* Dummy;
	freopen_s(&Dummy, "CONOUT$", "w", stdout);

	HANDLE hConsoleIn = GetStdHandle(STD_INPUT_HANDLE);
	if (hConsoleIn && hConsoleIn != INVALID_HANDLE_VALUE)
	{
		DWORD Mode = 0;
		if (GetConsoleMode(hConsoleIn, &Mode))
		{
			Mode &= ~ENABLE_QUICK_EDIT_MODE;
			Mode |= ENABLE_EXTENDED_FLAGS;
			SetConsoleMode(hConsoleIn, Mode);
		}
	}

	g_UnloadEvent = CreateEventW(nullptr, TRUE, FALSE, L"Local\\ReadyOrNot_Enhanced_Unload");
	if (g_UnloadEvent)
		ResetEvent(g_UnloadEvent);

	std::cout << "Cheat Injecting...\n";
	DX12::ResetLog();
	DX12::Log("[Init] MainThread start (hModule=%p)", (void*)hModule);

	Localization::Initialize();
	ConfigManager::LoadSettings();
	Cheats::SyncCustomPlayerNameBuffer();
	MiscSettings.CurrentLanguage = Localization::CurrentLanguage;
	DX12::Log("[Init] ConfigManager::LoadSettings done");

	extern std::atomic<HMODULE> g_hModule;
	g_hModule.store(hModule);

	int Attempts = 0;

	while (!UEngine::GetEngine() && Attempts < 50)
	{
		Attempts++;
		printf("Waiting for game to load...\n");
		Sleep(100);
	}
	DX12::Log("[Init] GEngine wait done (attempts=%d engine=%p)", Attempts, (void*)UEngine::GetEngine());

	MH_STATUS Status = MH_Initialize();
	if (Status != MH_OK)
	{
		printf("[ERROR] MinHook failed to init: %d", Status);
		DX12::Log("[Init] MH_Initialize failed: %d", (int)Status);
		Cleaning.store(true);
		Cleanup(hModule);
		return 0;
	}

	Hooks::HookSteamPersonaName();

	Sleep(1000); // Wait a second to ensure everything is loaded	

	if (!Engine::HookPresent())
	{
		printf("[ERROR] Failed to initialize engine hooks.\n");
		DX12::Log("[Init] Engine::HookPresent failed");
		Cleaning.store(true);
		Cleanup(hModule);
		return 0;
	}
	else
	{
		printf("Engine hooks initialized successfully.\n");
		DX12::Log("[Init] Engine::HookPresent ok (PresentAddr=%p)", Engine::PresentAddr);
	}

	Sleep(1000); // Wait a second to ensure everything is loaded	

	std::cout << "Cheat Injected\n";

	const bool bPeHooked = Hooks::HookProcessEvent();
	DX12::Log("[Init] Hooks::HookProcessEvent result=%d", (int)bPeHooked);

	const bool bLobbyRangeHooked = Hooks::HookLobbyFiringRange();
	DX12::Log("[Init] Hooks::HookLobbyFiringRange result=%d", (int)bLobbyRangeHooked);

	while (!Cleaning.load())
	{
		if (g_UnloadEvent)
		{
			if (WaitForSingleObject(g_UnloadEvent, 100) == WAIT_OBJECT_0)
			{
				Cleaning.store(true);
				break;
			}
		}
		else
		{
			Sleep(100);
		}
	}
	
	Cleanup(hModule);

	return 0;
}
