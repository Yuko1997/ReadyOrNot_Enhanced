#include "pch.h"
#include "Engine.h"
#include "EngineHooks.h"
#include "OverlayWindow.h"
#include "DX12Backend.hpp"
#include "GUI/Menu.h"
#include "Config/ConfigManager.h"

extern int Frames;
extern bool SettingsLoaded;
extern std::atomic<int> g_ProcessEventCount;
extern std::atomic<int> g_LobbyFiringRangeHookCount;
extern std::atomic<int> g_SteamNameHookCount;
extern std::atomic<int> g_WsSendHookCount;
extern std::atomic<int> g_EosP2PHookCount;
extern std::atomic<int> g_EosNatQueryInFlight;
extern std::atomic<bool> Cleaning;

namespace
{
	bool g_MinHookInitialized = false;
	bool g_BulletTimeModified = false;
	float g_SavedTimeDilation = 1.0f;
	UWorld* g_BulletTimeWorld = nullptr;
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

	struct FrameTiming
	{
		double T1 = 0.0;
		double T2 = 0.0;
		double T3 = 0.0;
		double Esp = 0.0;
	};

	int ImGuiKeyToVirtualKey(ImGuiKey key)
	{
		if (key >= ImGuiKey_A && key <= ImGuiKey_Z)
			return 'A' + (key - ImGuiKey_A);
		if (key >= ImGuiKey_0 && key <= ImGuiKey_9)
			return '0' + (key - ImGuiKey_0);
		if (key >= ImGuiKey_F1 && key <= ImGuiKey_F24)
			return VK_F1 + (key - ImGuiKey_F1);
		if (key >= ImGuiKey_Keypad0 && key <= ImGuiKey_Keypad9)
			return VK_NUMPAD0 + (key - ImGuiKey_Keypad0);

		switch (key)
		{
		case ImGuiKey_Tab: return VK_TAB;
		case ImGuiKey_LeftArrow: return VK_LEFT;
		case ImGuiKey_RightArrow: return VK_RIGHT;
		case ImGuiKey_UpArrow: return VK_UP;
		case ImGuiKey_DownArrow: return VK_DOWN;
		case ImGuiKey_PageUp: return VK_PRIOR;
		case ImGuiKey_PageDown: return VK_NEXT;
		case ImGuiKey_Home: return VK_HOME;
		case ImGuiKey_End: return VK_END;
		case ImGuiKey_Insert: return VK_INSERT;
		case ImGuiKey_Delete: return VK_DELETE;
		case ImGuiKey_Backspace: return VK_BACK;
		case ImGuiKey_Space: return VK_SPACE;
		case ImGuiKey_Enter: return VK_RETURN;
		case ImGuiKey_Escape: return VK_ESCAPE;
		case ImGuiKey_LeftCtrl: return VK_LCONTROL;
		case ImGuiKey_LeftShift: return VK_LSHIFT;
		case ImGuiKey_LeftAlt: return VK_LMENU;
		case ImGuiKey_LeftSuper: return VK_LWIN;
		case ImGuiKey_RightCtrl: return VK_RCONTROL;
		case ImGuiKey_RightShift: return VK_RSHIFT;
		case ImGuiKey_RightAlt: return VK_RMENU;
		case ImGuiKey_RightSuper: return VK_RWIN;
		case ImGuiKey_Menu: return VK_APPS;
		case ImGuiKey_Apostrophe: return VK_OEM_7;
		case ImGuiKey_Comma: return VK_OEM_COMMA;
		case ImGuiKey_Minus: return VK_OEM_MINUS;
		case ImGuiKey_Period: return VK_OEM_PERIOD;
		case ImGuiKey_Slash: return VK_OEM_2;
		case ImGuiKey_Semicolon: return VK_OEM_1;
		case ImGuiKey_Equal: return VK_OEM_PLUS;
		case ImGuiKey_LeftBracket: return VK_OEM_4;
		case ImGuiKey_Backslash: return VK_OEM_5;
		case ImGuiKey_RightBracket: return VK_OEM_6;
		case ImGuiKey_GraveAccent: return VK_OEM_3;
		case ImGuiKey_CapsLock: return VK_CAPITAL;
		case ImGuiKey_ScrollLock: return VK_SCROLL;
		case ImGuiKey_NumLock: return VK_NUMLOCK;
		case ImGuiKey_PrintScreen: return VK_SNAPSHOT;
		case ImGuiKey_Pause: return VK_PAUSE;
		case ImGuiKey_KeypadDecimal: return VK_DECIMAL;
		case ImGuiKey_KeypadDivide: return VK_DIVIDE;
		case ImGuiKey_KeypadMultiply: return VK_MULTIPLY;
		case ImGuiKey_KeypadSubtract: return VK_SUBTRACT;
		case ImGuiKey_KeypadAdd: return VK_ADD;
		case ImGuiKey_KeypadEnter: return VK_RETURN;
		case ImGuiKey_MouseLeft: return VK_LBUTTON;
		case ImGuiKey_MouseRight: return VK_RBUTTON;
		case ImGuiKey_MouseMiddle: return VK_MBUTTON;
		case ImGuiKey_MouseX1: return VK_XBUTTON1;
		case ImGuiKey_MouseX2: return VK_XBUTTON2;
		default: return 0;
		}
	}

	bool IsHotkeyDown(ImGuiKey key)
	{
		const int vk = ImGuiKeyToVirtualKey(key);
		if (vk == 0)
			return false;
		return (GetAsyncKeyState(vk) & 0x8000) != 0;
	}

	bool IsHotkeyPressedEdge(ImGuiKey key, bool& wasDown)
	{
		const int vk = ImGuiKeyToVirtualKey(key);
		if (vk == 0)
		{
			wasDown = false;
			return false;
		}
		const bool isDown = (GetAsyncKeyState(vk) & 0x8000) != 0;
		const bool pressed = isDown && !wasDown;
		wasDown = isDown;
		return pressed;
	}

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

	void RunGameThreadCheats(FrameTiming& Timing)
	{
		static UWorld* LastWorld = nullptr;
		static bool LastLoading = false;
		static uint64_t LoadingStartMs = 0;
		static bool LoadingDiagLogged = false;
		static UWorld* GraceWorld = nullptr;
		static uint64_t GraceUntilMs = 0;
		static bool GraceInitialized = false;
		static bool s_WasEspEnabled = false;
		static int GameFrame = 0;

		GVars.AutoSetVariables();
		Timing.T1 = QpcSeconds();

		const uint64_t NowMs = GetTickCount64();

		if (GVars.World != LastWorld)
		{
			Cheats::ClearPendingWorldQueues();
			g_CanDrawReticle.store(false, std::memory_order_relaxed);
			g_BulletTimeModified = false;
			g_BulletTimeWorld = nullptr;
			g_SavedTimeDilation = 1.0f;
			s_WasEspEnabled = false;
			DX12::Log("[gt %d] world=%p (%s) persistent=%p gamestate=%p", GameFrame, (void*)GVars.World, GVars.World ? GVars.World->GetName().c_str() : "null", (void*)GVars.Level, (void*)GVars.GameState);
			LastWorld = GVars.World;
			if (Utils::bIsLoading.load())
			{
				LoadingStartMs = NowMs;
				LoadingDiagLogged = false;
			}
		}

		const bool bCurLoading = Utils::bIsLoading.load();
		if (bCurLoading != LastLoading)
		{
			DX12::Log("[gt %d] loading=%d", GameFrame, (int)bCurLoading);
			LastLoading = bCurLoading;
			LoadingStartMs = bCurLoading ? NowMs : 0;
			LoadingDiagLogged = false;
		}

		if (bCurLoading && !LoadingDiagLogged && LoadingStartMs != 0 && (NowMs - LoadingStartMs) >= 6000)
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
			DX12::Log("[gt %d] world changed (%p -> %p), overlay paused for 1500ms", GameFrame, (void*)GraceWorld, (void*)GVars.World);
			GraceWorld = GVars.World;
			GraceUntilMs = NowMs + 1500;
		}

		// Keep NetworkStabilizer active even during loading/travel so InitialConnectTimeout and KeepAliveTime stay patched.
		Cheats::UpdateNetworkStabilizer();

		const bool bGraceActive = (GraceUntilMs != 0 && NowMs < GraceUntilMs);
		if (!GVars.World || !GVars.Level || bGraceActive || bCurLoading)
		{
			g_OverlayPausedForWorldGrace.store(!GVars.World || !GVars.Level || bGraceActive, std::memory_order_release);
			g_CanDrawReticle.store(false, std::memory_order_relaxed);
			Timing.T2 = Timing.T1;
			Timing.T3 = Timing.T1;
			GameFrame++;
			return;
		}
		g_OverlayPausedForWorldGrace.store(false, std::memory_order_release);

		Cheats::UpdateOfficialScore();

		if (CVars.BulletTime)
		{
			if (GVars.World && GVars.World->K2_GetWorldSettings())
			{
				AWorldSettings* WS = GVars.World->K2_GetWorldSettings();
				if (!g_BulletTimeModified || g_BulletTimeWorld != GVars.World)
				{
					g_SavedTimeDilation = WS->TimeDilation;
					g_BulletTimeWorld = GVars.World;
					g_BulletTimeModified = true;
				}
				WS->TimeDilation = 0.3f;
			}
		}
		else if (g_BulletTimeModified)
		{
			Cheats::RestoreBulletTimeOnGameThread();
		}

		bool bCanDrawReticle = false;
		if (CVars.Reticle && GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			bCanDrawReticle = true;
			if (MiscSettings.ReticleWhenThrowing && GVars.ReadyOrNotChar->IsA(APlayerCharacter::StaticClass()))
			{
				auto* PlayerChar = static_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
				ABaseItem* Equipped = PlayerChar->GetEquippedItem();
				if (!PlayerChar->bQuickThrowing || !Equipped ||
					(Equipped->ItemType != EItemType::IT_Grenade && Equipped->ItemType != EItemType::IT_GrenadeNonLethal))
				{
					bCanDrawReticle = false;
				}
			}
		}
		g_CanDrawReticle.store(bCanDrawReticle, std::memory_order_relaxed);

		if (CVars.Aimbot)
			Cheats::Aimbot();
		else
			Cheats::SetAimbotSnapLineTarget(false, FVector{});

		if (CVars.ESP || (CVars.SilentAim && SilentAimSettings.DrawArrow) || (CVars.Aimbot && AimbotSettings.DrawArrow))
		{
			const double EspStart = QpcSeconds();
			Cheats::CaptureESPOnGameThread();
			Timing.Esp = QpcSeconds() - EspStart;
		}
		if (s_WasEspEnabled && !CVars.ESP)
			Cheats::RestoreEspModifications();
		s_WasEspEnabled = CVars.ESP;

		if (CVars.TriggerBot) Cheats::TriggerBot();
		Cheats::SetPlayerSpeed();
		Cheats::ToggleInfAmmo();
		if (CVars.AutoReload) Cheats::UpdateAutoReload();
		Cheats::UpdateAutoHeal();
		if (CVars.InstantTool) Cheats::UpdateInstantTool();
		if (CVars.InstantArrest) Cheats::UpdateInstantArrest();
		Cheats::UpdateThirdPerson();
		Cheats::UpdateSpinBot();
		Cheats::UpdateLobbyWeapons();
		Cheats::UpdateNonLethalBullets();
		Cheats::UpdateCustomPlayerName();
		Cheats::UpdateCustomArmourSlots();
		if (CVars.FullScoreOnKill) Cheats::UpdateFullScoreOnKill();

		Timing.T2 = QpcSeconds();
		Timing.T3 = Timing.T2;
		GameFrame++;
	}

	void TickGameThreadFrameCppCatch(FrameTiming& Timing)
	{
		try
		{
			RunGameThreadCheats(Timing);
		}
		catch (...)
		{
			DX12::Log("[gt] C++ exception in game thread frame");
		}
	}

	void SafeTickGameThreadFrame(FrameTiming& Timing)
	{
		__try
		{
			TickGameThreadFrameCppCatch(Timing);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] game thread frame exception 0x%08X", GetExceptionCode());
		}
	}

	void RunOverlayFrame(int TraceFrame, bool bTrace, FrameTiming& Timing)
	{
		const bool bCapturingKeybind = GUI::IsCapturingKeybind();
		const int AimbotKeyValue = static_cast<int>(AimbotSettings.AimbotKey);
		const bool bAimbotKeyValid = AimbotKeyValue > static_cast<int>(ImGuiKey_None) && AimbotKeyValue < static_cast<int>(ImGuiKey_NamedKey_END);
		const bool bAimbotKeyHeld = bAimbotKeyValid ? IsHotkeyDown(AimbotSettings.AimbotKey) : true;
		AimbotKeyDown.store(!bCapturingKeybind && bAimbotKeyHeld, std::memory_order_relaxed);

		static bool TriggerKeyWasDown = false;
		const bool bTriggerKeyPressed = GUI::TriggerBotKey != ImGuiKey_None && IsHotkeyPressedEdge(GUI::TriggerBotKey, TriggerKeyWasDown);
		if (bTriggerKeyPressed && !bCapturingKeybind)
			CVars.TriggerBot = !CVars.TriggerBot;

		static bool EspKeyWasDown = false;
		const bool bEspKeyPressed = GUI::ESPKey != ImGuiKey_None && IsHotkeyPressedEdge(GUI::ESPKey, EspKeyWasDown);
		if (bEspKeyPressed && !bCapturingKeybind)
			CVars.ESP = !CVars.ESP;

		static bool RefillKeyWasDown = false;
		const bool bRefillKeyPressed = GUI::RefillLoadoutKey != ImGuiKey_None && IsHotkeyPressedEdge(GUI::RefillLoadoutKey, RefillKeyWasDown);
		if (bRefillKeyPressed && !bCapturingKeybind)
			Cheats::EnqueueGameThreadAction([]() { Cheats::RefillLoadout(); });

		Timing.T1 = QpcSeconds();

		GUI::RenderMenu();
		Cheats::RenderNetworkHUD();
		Timing.T2 = QpcSeconds();
		if (bTrace) DX12::Log("[frame %d] menu done", TraceFrame);

		if (!Utils::bIsLoading.load() && !g_OverlayPausedForWorldGrace.load(std::memory_order_acquire))
		{
			if (CVars.RenderOptions) Cheats::RenderEnabledOptions();
			if (CVars.ListPlayers) Cheats::ListPlayers();

			if (CVars.ESP || (CVars.SilentAim && SilentAimSettings.DrawArrow) || (CVars.Aimbot && AimbotSettings.DrawArrow))
			{
				const double EspStart = QpcSeconds();
				Cheats::RenderESP();
				Timing.Esp = QpcSeconds() - EspStart;
				if (bTrace) DX12::Log("[frame %d] esp done", TraceFrame);
			}

			if (CVars.SilentAim && SilentAimSettings.DrawFOV)
				Utils::DrawFOV(SilentAimSettings.MaxFOV, SilentAimSettings.FOVThickness);

			if (CVars.Aimbot && AimbotSettings.DrawFOV)
				Utils::DrawFOV(AimbotSettings.MaxFOV, AimbotSettings.FOVThickness);

			if (CVars.Reticle)
				Cheats::DrawReticle();
		}

		Timing.T3 = QpcSeconds();
		if (bTrace) DX12::Log("[frame %d] overlay draw done", TraceFrame);
	}

	void RunOverlayFrameCppCatch(int TraceFrame, bool bTrace, FrameTiming& Timing)
	{
		try
		{
			RunOverlayFrame(TraceFrame, bTrace, Timing);
		}
		catch (...)
		{
			DX12::Log("[frame %d] C++ exception in overlay frame", TraceFrame);
		}
	}

	void SafeRunOverlayFrame(int TraceFrame, bool bTrace, FrameTiming& Timing)
	{
		__try
		{
			RunOverlayFrameCppCatch(TraceFrame, bTrace, Timing);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] overlay frame exception 0x%08X", GetExceptionCode());
		}
	}
}

void Cheats::RestoreBulletTimeOnGameThread()
{
	if (!g_BulletTimeModified)
		return;
	UWorld* LiveWorld = UWorld::GetWorld();
	if (LiveWorld && LiveWorld == g_BulletTimeWorld && LiveWorld->VTable && LiveWorld->K2_GetWorldSettings())
	{
		LiveWorld->K2_GetWorldSettings()->TimeDilation = g_SavedTimeDilation;
		DX12::Log("[UnloadRestore][BulletTime] TimeDilation=%.3f", g_SavedTimeDilation);
	}
	g_BulletTimeModified = false;
	g_BulletTimeWorld = nullptr;
	g_SavedTimeDilation = 1.0f;
}

void TickGameThreadFrame()
{
	if (g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
		return;

	const double PerfT0 = QpcSeconds();
	FrameTiming Timing{ PerfT0, PerfT0, PerfT0, 0.0 };
	SafeTickGameThreadFrame(Timing);
}

void TickOverlayFrame()
{
	if (Frames > 0 && Frames % 3000 == 0 && MiscSettings.ShouldAutoSave && SettingsLoaded)
	{
		ConfigManager::SaveSettings();
	}
	Frames++;

	static int TraceFrame = 0;
	const bool bTrace = (TraceFrame < 8);
	if (bTrace) DX12::Log("[frame %d] frame begin", TraceFrame);

	const double PerfT0 = QpcSeconds();
	FrameTiming Timing{ PerfT0, PerfT0, PerfT0, 0.0 };

	SafeRunOverlayFrame(TraceFrame, bTrace, Timing);

	const double PerfT1 = Timing.T1;
	const double PerfT2 = Timing.T2;
	const double PerfT3 = Timing.T3;
	const double PerfEsp = Timing.Esp;
	const double PerfT4 = QpcSeconds();

	if (!Utils::bIsLoading.load() && !g_OverlayPausedForWorldGrace.load(std::memory_order_acquire))
	{
		static double Acc[5] = {};
		static int PerfFrames = 0;

		Acc[0] += PerfT1 - PerfT0;
		Acc[1] += PerfT2 - PerfT1;
		Acc[2] += PerfEsp;
		Acc[3] += (PerfT3 - PerfT2) - PerfEsp;
		Acc[4] += PerfT4 - PerfT0;

		if (++PerfFrames >= 1800)
		{
			const double Scale = 1000.0 / PerfFrames;
			DX12::Log("[perf] keys=%.2fms menu=%.2fms espDraw=%.2fms overlayOther=%.2fms overlayTotal=%.2fms",
				Acc[0] * Scale, Acc[1] * Scale, Acc[2] * Scale, Acc[3] * Scale, Acc[4] * Scale);

			for (double& Value : Acc) Value = 0.0;
			PerfFrames = 0;
		}
	}

	TraceFrame++;
}

static HANDLE g_UnloadEvent = nullptr;

static void Cleanup(HMODULE hModule)
{
	DX12::Log("[Cleanup] start (hModule=%p)", (void*)hModule);
	if (Utils::bIsLoading.load())
		LogLoadingDiag("cleanup");

	bool bCanUnloadModule = (hModule != nullptr);

	// 1. Save settings BEFORE tearing down runtime CVars so toggles persist across reload/exit.
	if (MiscSettings.ShouldAutoSave && SettingsLoaded)
		ConfigManager::SaveSettings();

	// 2. Freeze UI and tell all hooks to stop active mutations/interceptions and pass through.
	GUI::ShowMenu = false;
	g_Unloading.store(true, std::memory_order_release);

	// 3. Synchronously execute full restoration on UE GameThread via hkProcessEvent.
	if (g_MinHookInitialized)
	{
		g_TeardownDone.store(false, std::memory_order_release);
		g_TeardownPending.store(true, std::memory_order_release);

		int WaitMs = 0;
		while (!g_TeardownDone.load(std::memory_order_acquire) && WaitMs < 2000)
		{
			Sleep(15);
			WaitMs += 15;
		}
		g_TeardownPending.store(false, std::memory_order_release);

		const bool bDone = g_TeardownDone.load(std::memory_order_acquire);
		DX12::Log("[Cleanup] GameThread full restore done=%d waitMs=%d eosNotifActive=%d eosNatInFlight=%d",
			(int)bDone, WaitMs, (int)Cheats::HasActiveEosNotifications(), g_EosNatQueryInFlight.load(std::memory_order_acquire));

		if (!bDone)
		{
			Cheats::RestoreExternalNetworkStateOnFallback();
			Cheats::ClearPendingWorldQueues();
		}
	}
	else
	{
		Cheats::RestoreExternalNetworkStateOnFallback();
		Cheats::ClearPendingWorldQueues();
	}

	// 4. Enter final teardown state, reset runtime CVars, and stop overlay & background workers.
	Cleaning.store(true, std::memory_order_release);

	CVars.Aimbot = false;
	CVars.ESP = false;
	CVars.SilentAim = false;
	CVars.TriggerBot = false;
	CVars.Reticle = false;
	CVars.SpeedEnabled = false;
	CVars.GodMode = false;
	CVars.AutoHeal = false;
	CVars.InstantTool = false;
	CVars.InstantArrest = false;
	CVars.ThirdPerson = false;
	CVars.SpinBot = false;
	CVars.InfAmmo = false;
	CVars.AutoReload = false;
	CVars.BulletTime = false;
	CVars.ForceOfficialScore = false;
	CVars.LobbyWeapons = false;
	CVars.NonLethalBullets = false;
	CVars.KindGun = false;
	CVars.CustomPlayerName = false;
	CVars.CustomArmourSlots = false;
	CVars.FullScoreOnKill = false;
	CVars.NetworkStabilizer = false;

	OverlayWindow::Stop();
	Cheats::ShutdownNetworkGeoIpWorker();

	// 5. Disable, drain, remove ALL MinHook hooks and uninitialize MinHook.
	if (g_MinHookInitialized)
	{
		const MH_STATUS DisableStatus = MH_DisableHook(MH_ALL_HOOKS);
		DX12::Log("[Cleanup] MH_DisableHook(ALL)=%d", (int)DisableStatus);

		auto AreAllHooksDrained = []() -> bool
		{
			return g_ProcessEventCount.load(std::memory_order_acquire) == 0 &&
				g_LobbyFiringRangeHookCount.load(std::memory_order_acquire) == 0 &&
				g_SteamNameHookCount.load(std::memory_order_acquire) == 0 &&
				g_WsSendHookCount.load(std::memory_order_acquire) == 0 &&
				g_EosP2PHookCount.load(std::memory_order_acquire) == 0;
		};

		for (int attempt = 0; attempt < 2; ++attempt)
		{
			int timeout = 150;
			while (!AreAllHooksDrained() && timeout-- > 0)
				Sleep(20);
			Sleep(150);
			if (AreAllHooksDrained())
				break;
		}

		// Wait for any in-flight asynchronous EOS NAT completion callback before freeing DLL memory.
		int NatWaitMs = 0;
		while (g_EosNatQueryInFlight.load(std::memory_order_acquire) > 0 && NatWaitMs < 1500)
		{
			Sleep(20);
			NatWaitMs += 20;
		}

		if (AreAllHooksDrained())
		{
			const MH_STATUS RemoveStatus = MH_RemoveHook(MH_ALL_HOOKS);
			const MH_STATUS UninitStatus = MH_Uninitialize();
			g_MinHookInitialized = false;
			DX12::Log("[Cleanup] MH_RemoveHook(ALL)=%d MH_Uninitialize=%d", (int)RemoveStatus, (int)UninitStatus);
		}
		else
		{
			bCanUnloadModule = false;
			DX12::Log("[Cleanup] hooks still in flight (pe=%d lobby=%d steam=%d ws=%d eos=%d); skipping FreeLibrary for safety",
				g_ProcessEventCount.load(), g_LobbyFiringRangeHookCount.load(),
				g_SteamNameHookCount.load(), g_WsSendHookCount.load(), g_EosP2PHookCount.load());
		}

		if (bCanUnloadModule && g_EosNatQueryInFlight.load(std::memory_order_acquire) > 0)
		{
			bCanUnloadModule = false;
			DX12::Log("[Cleanup] EOS NAT query still in flight (%d); skipping FreeLibrary for safety",
				g_EosNatQueryInFlight.load());
		}

		if (bCanUnloadModule && Cheats::HasActiveEosNotifications())
		{
			bCanUnloadModule = false;
			DX12::Log("[Cleanup] EOS notifications still active; skipping FreeLibrary for safety");
		}
	}

	// 6. Close unload event and free module (or pin as last-resort safety fallback).
	if (g_UnloadEvent)
	{
		CloseHandle(g_UnloadEvent);
		g_UnloadEvent = nullptr;
	}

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
	g_UnloadEvent = CreateEventW(nullptr, TRUE, FALSE, L"Local\\ReadyOrNot_Enhanced_Unload");
	if (g_UnloadEvent)
		ResetEvent(g_UnloadEvent);

	DX12::ResetLog();
	DX12::Log("[Init] MainThread start (hModule=%p)", (void*)hModule);

	Localization::Initialize();
	ConfigManager::LoadSettings();
	Cheats::SyncCustomPlayerNameBuffer();
	MiscSettings.CurrentLanguage = Localization::CurrentLanguage;
	DX12::Log("[Init] ConfigManager::LoadSettings done");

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
		g_Unloading.store(true, std::memory_order_release);
		Cleaning.store(true, std::memory_order_release);
		Cleanup(hModule);
		return 0;
	}
	g_MinHookInitialized = true;

	if (!OverlayWindow::Start(hModule, TickOverlayFrame))
	{
		printf("[ERROR] Failed to initialize standalone overlay window.\n");
		DX12::Log("[Init] OverlayWindow::Start failed");
		g_Unloading.store(true, std::memory_order_release);
		Cleaning.store(true, std::memory_order_release);
		Cleanup(hModule);
		return 0;
	}
	else
	{
		printf("Standalone overlay window thread started.\n");
		DX12::Log("[Init] OverlayWindow::Start launched");
	}

	const bool bSteamHooked = Hooks::HookSteamPersonaName();
	DX12::Log("[Init] Hooks::HookSteamPersonaName queued=%d", (int)bSteamHooked);

	const bool bPeHooked = Hooks::HookProcessEvent();
	DX12::Log("[Init] Hooks::HookProcessEvent queued=%d", (int)bPeHooked);

	const bool bLobbyRangeHooked = Hooks::HookLobbyFiringRange();
	DX12::Log("[Init] Hooks::HookLobbyFiringRange queued=%d", (int)bLobbyRangeHooked);

	const bool bGeoIpHooked = Hooks::HookNetworkGeoIp();
	DX12::Log("[Init] Hooks::HookNetworkGeoIp queued=%d", (int)bGeoIpHooked);

	const bool bEosP2PHooked = Hooks::HookEosP2P();
	DX12::Log("[Init] Hooks::HookEosP2P queued=%d", (int)bEosP2PHooked);

	const MH_STATUS ApplyStatus = MH_ApplyQueued();
	DX12::Log("[Init] MH_ApplyQueued result=%d", (int)ApplyStatus);

	std::cout << "Cheat Injected\n";

	while (!g_Unloading.load(std::memory_order_acquire) && !Cleaning.load(std::memory_order_acquire))
	{
		if (OverlayWindow::HasFailed())
		{
			DX12::Log("[Init] OverlayWindow failed during startup; triggering cleanup");
			g_Unloading.store(true, std::memory_order_release);
			break;
		}
		if (g_UnloadEvent)
		{
			if (WaitForSingleObject(g_UnloadEvent, 100) == WAIT_OBJECT_0)
			{
				g_Unloading.store(true, std::memory_order_release);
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
