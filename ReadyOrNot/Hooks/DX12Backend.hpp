#pragma once

#include <d3d12.h>
#include <dxgi1_4.h>

namespace DX12
{
	void CaptureCommandQueue(ID3D12CommandQueue* Queue);
	bool Init(HWND Hwnd, IDXGISwapChain* SwapChain);
	bool SafeInit(HWND Hwnd, IDXGISwapChain* SwapChain);
	bool IsActive();
	void NewFrame();
	void Render(IDXGISwapChain* SwapChain);
	void SafeRender(IDXGISwapChain* SwapChain);
	void ResizeBegin();
	void ResizeEnd(IDXGISwapChain* SwapChain);
	void Shutdown();
	void SafeShutdown();
	int InFlightCommandLists();
	void ResetLog();
	void Log(const char* Format, ...);
}
