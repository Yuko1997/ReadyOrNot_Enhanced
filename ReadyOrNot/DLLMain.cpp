#include "pch.h"
#include "Hooks/EngineHooks.h"
#include <atomic>

// Global state variables

int Frames = 0;
bool SettingsLoaded = false;

std::atomic<int> g_ProcessEventCount{ 0 };
std::atomic<bool> Cleaning{ false };

// DLL entry point
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
	switch (reason) {
	case DLL_PROCESS_ATTACH:
	{
		DisableThreadLibraryCalls(hModule);

		if (HANDLE hThread = CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)MainThread, hModule, 0, nullptr))
			CloseHandle(hThread);
		break;
	}
	case DLL_PROCESS_DETACH:
		g_Unloading.store(true, std::memory_order_release);
		Cleaning.store(true, std::memory_order_release);
		break;
	}

	return TRUE;
}
