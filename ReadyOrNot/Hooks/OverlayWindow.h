#pragma once
#include <Windows.h>
#include <functional>

namespace OverlayWindow
{
	bool Start(HMODULE hModule, std::function<void()> onFrame);
	void Stop();
	bool IsRunning();
	bool HasFailed();
}
