#include "pch.h"
#include "Engine.h"
#include "DX12Backend.hpp"

#include "backends/imgui_impl_dx12.h"

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "d3dcompiler.lib")

#include <cstdio>
#include <cstdarg>
#include <mutex>

namespace
{
	std::mutex					g_LogMutex;
	constexpr int   FramesInFlight = 3;
	constexpr UINT  SrvHeapSize = 64;

	ID3D12Device*				g_Device = nullptr;
	std::atomic<ID3D12CommandQueue*> g_Queue{ nullptr };
	ID3D12DescriptorHeap*		g_SrvHeap = nullptr;
	ID3D12DescriptorHeap*		g_RtvHeap = nullptr;
	ID3D12GraphicsCommandList*	g_CommandList = nullptr;
	ID3D12CommandAllocator*		g_Allocators[FramesInFlight] = {};
	ID3D12Fence*				g_Fence = nullptr;
	UINT64						g_FenceValues[FramesInFlight] = {};
	UINT64						g_LastSignaledValue = 0;
	HANDLE						g_FenceEvent = nullptr;
	ID3D12Resource*				g_BackBuffers[8] = {};
	D3D12_CPU_DESCRIPTOR_HANDLE	g_RtvHandles[8] = {};
	IDXGISwapChain*				g_BoundSwapChain = nullptr;
	IDXGISwapChain3*			g_SwapChain3 = nullptr;
	void*						g_HookedExecuteTargets[2] = {};
	bool						g_Active = false;
	bool						g_InitFailed = false;
	bool						g_RenderDisabled = false;
	bool						g_QueueProbeAttempted = false;
	bool						g_NativeQueueProbeAttempted = false;
	int							g_QueueWaitFrames = 0;
	std::atomic<int>			g_ExecuteInFlight{ 0 };
	int							g_FrameIndex = 0;
	UINT						g_BufferCount = 0;
	UINT						g_RtvDescriptorSize = 0;
	UINT						g_SrvDescriptorSize = 0;
	UINT						g_SrvNext = 0;
	std::vector<UINT>			g_SrvFreeSlots;

	using tExecuteCommandLists = void (STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
	tExecuteCommandLists oExecuteCommandLists[2] = {};

	void HandleExecuteCommandLists(int Slot, ID3D12CommandQueue* Queue, UINT NumCommandLists, ID3D12CommandList* const* CommandLists)
	{
		g_ExecuteInFlight.fetch_add(1);

		if (Queue && !g_Queue.load(std::memory_order_acquire))
		{
			const D3D12_COMMAND_QUEUE_DESC Desc = Queue->GetDesc();
			if (Desc.Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
				DX12::CaptureCommandQueue(Queue);
		}

		if (oExecuteCommandLists[Slot])
			oExecuteCommandLists[Slot](Queue, NumCommandLists, CommandLists);
		g_ExecuteInFlight.fetch_sub(1);
	}

	void STDMETHODCALLTYPE hkExecuteCommandLists0(ID3D12CommandQueue* Queue, UINT NumCommandLists, ID3D12CommandList* const* CommandLists)
	{
		HandleExecuteCommandLists(0, Queue, NumCommandLists, CommandLists);
	}

	void STDMETHODCALLTYPE hkExecuteCommandLists1(ID3D12CommandQueue* Queue, UINT NumCommandLists, ID3D12CommandList* const* CommandLists)
	{
		HandleExecuteCommandLists(1, Queue, NumCommandLists, CommandLists);
	}

	bool InstallExecuteHook(int Slot, void** VTable, const char* Tag)
	{
		if (Slot < 0 || Slot >= 2 || !VTable || !VTable[10]) return false;
		void* Target = VTable[10];
		for (int i = 0; i < 2; ++i)
		{
			if (g_HookedExecuteTargets[i] == Target)
				return true;
		}

		void* Detour = (Slot == 0) ? reinterpret_cast<void*>(&hkExecuteCommandLists0) : reinterpret_cast<void*>(&hkExecuteCommandLists1);
		const MH_STATUS CreateStatus = MH_CreateHook(Target, Detour, reinterpret_cast<void**>(&oExecuteCommandLists[Slot]));
		const MH_STATUS EnableStatus = (CreateStatus == MH_OK || CreateStatus == MH_ERROR_ALREADY_CREATED)
			? MH_EnableHook(Target)
			: CreateStatus;
		DX12::Log("[DX12] InstallExecuteHook(%s) target=%p create=%d enable=%d", Tag ? Tag : "?", Target, (int)CreateStatus, (int)EnableStatus);

		if (CreateStatus != MH_OK && CreateStatus != MH_ERROR_ALREADY_CREATED) return false;
		if (EnableStatus != MH_OK && EnableStatus != MH_ERROR_ENABLED) return false;

		g_HookedExecuteTargets[Slot] = Target;
		return true;
	}

	void SrvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* OutCpu, D3D12_GPU_DESCRIPTOR_HANDLE* OutGpu)
	{
		*OutCpu = {};
		*OutGpu = {};
		if (!g_SrvHeap) return;

		UINT Slot = 0;
		if (!g_SrvFreeSlots.empty())
		{
			Slot = g_SrvFreeSlots.back();
			g_SrvFreeSlots.pop_back();
		}
		else if (g_SrvNext < SrvHeapSize)
		{
			Slot = g_SrvNext++;
		}
		else
		{
			return;
		}

		OutCpu->ptr = g_SrvHeap->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<SIZE_T>(Slot) * g_SrvDescriptorSize;
		OutGpu->ptr = g_SrvHeap->GetGPUDescriptorHandleForHeapStart().ptr + static_cast<UINT64>(Slot) * g_SrvDescriptorSize;
	}

	void SrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE CpuHandle, D3D12_GPU_DESCRIPTOR_HANDLE)
	{
		if (!g_SrvHeap || !CpuHandle.ptr) return;

		const SIZE_T Base = g_SrvHeap->GetCPUDescriptorHandleForHeapStart().ptr;
		if (CpuHandle.ptr < Base) return;

		const UINT Slot = static_cast<UINT>((CpuHandle.ptr - Base) / g_SrvDescriptorSize);
		if (Slot < SrvHeapSize) g_SrvFreeSlots.push_back(Slot);
	}

	void ReleaseRenderTargets()
	{
		for (UINT i = 0; i < 8; i++)
		{
			if (g_BackBuffers[i])
			{
				g_BackBuffers[i]->Release();
				g_BackBuffers[i] = nullptr;
			}
			g_RtvHandles[i] = {};
		}
	}

	bool CreateRenderTargets(IDXGISwapChain* SwapChain)
	{
		if (!g_Device || !g_RtvHeap) return false;

		for (UINT i = 0; i < g_BufferCount && i < 8; i++)
		{
			if (FAILED(SwapChain->GetBuffer(i, IID_PPV_ARGS(&g_BackBuffers[i]))))
				return false;

			g_RtvHandles[i].ptr = g_RtvHeap->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<SIZE_T>(i) * g_RtvDescriptorSize;
			g_Device->CreateRenderTargetView(g_BackBuffers[i], nullptr, g_RtvHandles[i]);
		}

		return true;
	}

	void WaitForGpu()
	{
		ID3D12CommandQueue* Queue = g_Queue.load(std::memory_order_acquire);
		if (!Queue || !g_Fence) return;

		++g_LastSignaledValue;
		if (SUCCEEDED(Queue->Signal(g_Fence, g_LastSignaledValue)))
		{
			if (g_Fence->GetCompletedValue() < g_LastSignaledValue)
			{
				g_Fence->SetEventOnCompletion(g_LastSignaledValue, g_FenceEvent);
				WaitForSingleObject(g_FenceEvent, 2000);
			}
		}

		for (int i = 0; i < FramesInFlight; i++)
			g_FenceValues[i] = 0;
	}

	ID3D12CommandAllocator* WaitForFrame()
	{
		const int Index = g_FrameIndex % FramesInFlight;
		ID3D12CommandAllocator* Allocator = g_Allocators[Index];

		if (Allocator && g_FenceValues[Index] && g_Fence && g_Fence->GetCompletedValue() < g_FenceValues[Index])
		{
			g_Fence->SetEventOnCompletion(g_FenceValues[Index], g_FenceEvent);
			WaitForSingleObject(g_FenceEvent, 2000);
		}

		return Allocator;
	}
}

void DX12::ResetLog()
{
	std::lock_guard<std::mutex> Lock(g_LogMutex);
	FILE* File = nullptr;
	if (fopen_s(&File, "ReadyOrNot_dx12.log", "w") != 0 || !File) return;
	fclose(File);
}

void DX12::Log(const char* Format, ...)
{
	std::lock_guard<std::mutex> Lock(g_LogMutex);
	FILE* File = nullptr;
	if (fopen_s(&File, "ReadyOrNot_dx12.log", "a") != 0 || !File) return;

	SYSTEMTIME Time;
	GetLocalTime(&Time);
	fprintf(File, "%02u:%02u:%02u.%03u ", Time.wHour, Time.wMinute, Time.wSecond, Time.wMilliseconds);

	va_list Args;
	va_start(Args, Format);
	vfprintf(File, Format, Args);
	va_end(Args);
	fputc('\n', File);
	fflush(File);
	fclose(File);
}

void DX12::CaptureCommandQueue(ID3D12CommandQueue* Queue)
{
	if (!Queue) return;

	ID3D12CommandQueue* Expected = nullptr;
	if (g_Queue.compare_exchange_strong(Expected, Queue, std::memory_order_acq_rel, std::memory_order_acquire))
	{
		Queue->AddRef();
		DX12::Log("[DX12] CaptureCommandQueue queue=%p", (void*)Queue);
	}
}

bool DX12::IsActive()
{
	return g_Active && !g_RenderDisabled;
}

int DX12::InFlightCommandLists()
{
	return g_ExecuteInFlight.load();
}

bool DX12::Init(HWND Hwnd, IDXGISwapChain* SwapChain)
{
	if (g_Active) return true;
	if (!SwapChain) return false;
	if (g_InitFailed) return false;

	// The queue that presents the swap chain is the only safe place to submit overlay work:
	// a queue captured from ExecuteCommandLists may be a different submission queue, and ordering
	// against Present is then undefined (device removal or a stalled GPU).
	ID3D12CommandQueue* SwapChainQueue = nullptr;
	if (SUCCEEDED(SwapChain->GetDevice(__uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&SwapChainQueue))) && SwapChainQueue)
	{
		ID3D12CommandQueue* OldQueue = g_Queue.exchange(SwapChainQueue, std::memory_order_acq_rel);
		if (OldQueue != SwapChainQueue)
		{
			if (OldQueue) OldQueue->Release();
			DX12::Log("[DX12] presenting queue adopted from swap chain");
		}
		else
		{
			OldQueue->Release();
		}
	}

	ID3D12CommandQueue* Queue = g_Queue.load(std::memory_order_acquire);

	if (!g_Device)
	{
		if (FAILED(SwapChain->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&g_Device))) || !g_Device)
		{
			DX12::Log("[DX12] swap chain does not expose ID3D12Device, resolving device from queue");
			if (!Queue || FAILED(Queue->GetDevice(IID_PPV_ARGS(&g_Device))) || !g_Device)
				return false;
		}
	}

	if (!Queue)
	{
		++g_QueueWaitFrames;
		if (g_QueueWaitFrames == 30 || g_QueueWaitFrames == 120)
			DX12::Log("[DX12] waiting for command queue (frame=%d)", g_QueueWaitFrames);

		if (g_QueueWaitFrames > 900)
		{
			DX12::Log("[DX12] no command queue captured, overlay disabled");
			g_InitFailed = true;
			return false;
		}

		if (!g_QueueProbeAttempted)
		{
			g_QueueProbeAttempted = true;

			D3D12_COMMAND_QUEUE_DESC QueueDesc = {};
			QueueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

			ID3D12CommandQueue* ProbeQueue = nullptr;
			if (SUCCEEDED(g_Device->CreateCommandQueue(&QueueDesc, IID_PPV_ARGS(&ProbeQueue))) && ProbeQueue)
			{
				InstallExecuteHook(0, *reinterpret_cast<void***>(ProbeQueue), "game-device");
				ProbeQueue->Release();
				DX12::Log("[DX12] queue hook installed from game device");
			}
		}

		if (!g_NativeQueueProbeAttempted && g_QueueWaitFrames >= 15)
		{
			g_NativeQueueProbeAttempted = true;

			ID3D12Device* NativeDev = nullptr;
			if (SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&NativeDev))) && NativeDev)
			{
				D3D12_COMMAND_QUEUE_DESC QueueDesc = {};
				QueueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;

				ID3D12CommandQueue* NativeQueue = nullptr;
				if (SUCCEEDED(NativeDev->CreateCommandQueue(&QueueDesc, IID_PPV_ARGS(&NativeQueue))) && NativeQueue)
				{
					InstallExecuteHook(1, *reinterpret_cast<void***>(NativeQueue), "native-device");
					NativeQueue->Release();
				}
				else
				{
					DX12::Log("[DX12] native fallback CreateCommandQueue failed");
				}
				NativeDev->Release();
			}
			else
			{
				DX12::Log("[DX12] native fallback D3D12CreateDevice failed");
			}
		}

		return false;
	}

	DXGI_SWAP_CHAIN_DESC Desc = {};
	const HRESULT DescHr = SwapChain->GetDesc(&Desc);
	if (FAILED(DescHr) || Desc.BufferCount == 0 || Desc.BufferCount > 8)
	{
		static bool LoggedInvalidDesc = false;
		if (!LoggedInvalidDesc)
		{
			LoggedInvalidDesc = true;
			DX12::Log("[DX12] GetDesc invalid (hr=0x%08lX buffers=%u)", DescHr, (unsigned)Desc.BufferCount);
		}
		return false;
	}

	// The queue is known now; drop the ExecuteCommandLists hook(s) so Streamline/DLSS-G keeps its
	// own interception chain untouched while frames are generated.
	if (g_HookedExecuteTargets[0] || g_HookedExecuteTargets[1])
		DX12::Log("[DX12] disabling ExecuteCommandLists hook(s)...");
	bool bRemovedAnyHook = false;
	for (int i = 0; i < 2; ++i)
	{
		if (g_HookedExecuteTargets[i])
		{
			MH_DisableHook(g_HookedExecuteTargets[i]);
			g_HookedExecuteTargets[i] = nullptr;
			bRemovedAnyHook = true;
		}
	}
	if (bRemovedAnyHook)
		DX12::Log("[DX12] queue captured, ExecuteCommandLists hook(s) removed");

	DX12::Log("[DX12] device=%p queue=%p buffers=%u format=%u", (void*)g_Device, (void*)Queue, Desc.BufferCount, (unsigned)Desc.BufferDesc.Format);

	g_BufferCount = Desc.BufferCount;
	g_BoundSwapChain = SwapChain;
	const DXGI_FORMAT RtvFormat = Desc.BufferDesc.Format;

	if (!g_SrvHeap)
	{
		D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
		HeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		HeapDesc.NumDescriptors = SrvHeapSize;
		HeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		const HRESULT Hr = g_Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(&g_SrvHeap));
		if (FAILED(Hr)) { DX12::Log("[DX12] CreateDescriptorHeap(SRV) failed hr=0x%08lX", Hr); return false; }
		g_SrvDescriptorSize = g_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	}

	if (!g_RtvHeap)
	{
		D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = {};
		HeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		HeapDesc.NumDescriptors = 8;
		const HRESULT Hr = g_Device->CreateDescriptorHeap(&HeapDesc, IID_PPV_ARGS(&g_RtvHeap));
		if (FAILED(Hr)) { DX12::Log("[DX12] CreateDescriptorHeap(RTV) failed hr=0x%08lX", Hr); return false; }
		g_RtvDescriptorSize = g_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	}

	if (!g_CommandList)
	{
		for (int i = 0; i < FramesInFlight; i++)
		{
			const HRESULT Hr = g_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_Allocators[i]));
			if (FAILED(Hr)) { DX12::Log("[DX12] CreateCommandAllocator[%d] failed hr=0x%08lX", i, Hr); return false; }
		}

		const HRESULT Hr = g_Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_Allocators[0], nullptr, IID_PPV_ARGS(&g_CommandList));
		if (FAILED(Hr)) { DX12::Log("[DX12] CreateCommandList failed hr=0x%08lX", Hr); return false; }
		g_CommandList->Close();
	}

	if (!g_Fence)
	{
		const HRESULT Hr = g_Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_Fence));
		if (FAILED(Hr)) { DX12::Log("[DX12] CreateFence failed hr=0x%08lX", Hr); return false; }
		g_FenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
		if (!g_FenceEvent) { DX12::Log("[DX12] CreateEventA(FenceEvent) failed err=%lu", GetLastError()); return false; }
	}

	if (!g_BackBuffers[0] && !CreateRenderTargets(SwapChain))
	{
		DX12::Log("[DX12] CreateRenderTargets failed");
		return false;
	}

	if (!g_SwapChain3)
		SwapChain->QueryInterface(IID_PPV_ARGS(&g_SwapChain3));

	ImGui_ImplDX12_InitInfo InitInfo;
	InitInfo.Device = g_Device;
	InitInfo.CommandQueue = Queue;
	InitInfo.NumFramesInFlight = FramesInFlight;
	InitInfo.RTVFormat = RtvFormat;
	InitInfo.DSVFormat = DXGI_FORMAT_UNKNOWN;
	InitInfo.SrvDescriptorHeap = g_SrvHeap;
	InitInfo.SrvDescriptorAllocFn = &SrvAlloc;
	InitInfo.SrvDescriptorFreeFn = &SrvFree;

	if (!ImGui_ImplDX12_Init(&InitInfo))
	{
		DX12::Log("[DX12] ImGui_ImplDX12_Init failed");
		std::cout << "[DX12] ImGui_ImplDX12_Init failed\n";
		g_InitFailed = true;
		return false;
	}

	DX12::Log("[DX12] backend ready");
	std::cout << "[DX12] Backend initialized (buffers: " << g_BufferCount << ")\n";
	g_Active = true;
	return true;
}

void DX12::NewFrame()
{
	ImGui_ImplDX12_NewFrame();
}

void DX12::Render(IDXGISwapChain* SwapChain)
{
	ID3D12CommandQueue* Queue = g_Queue.load(std::memory_order_acquire);
	if (!g_Active || !g_CommandList || !Queue || !SwapChain) return;
	if (!ImGui::GetDrawData()) return;

	if (g_BoundSwapChain && SwapChain != g_BoundSwapChain)
	{
		DX12::Log("[DX12] swap chain changed (%p -> %p), rebinding render targets", (void*)g_BoundSwapChain, (void*)SwapChain);
		WaitForGpu();
		if (g_SwapChain3) { g_SwapChain3->Release(); g_SwapChain3 = nullptr; }
		ReleaseRenderTargets();

		g_BoundSwapChain = SwapChain;
		DXGI_SWAP_CHAIN_DESC Desc = {};
		if (FAILED(SwapChain->GetDesc(&Desc)) || Desc.BufferCount == 0 || Desc.BufferCount > 8)
		{
			DX12::Log("[DX12] failed to query new swap chain desc");
			return;
		}
		g_BufferCount = Desc.BufferCount;
		SwapChain->QueryInterface(IID_PPV_ARGS(&g_SwapChain3));
		if (!CreateRenderTargets(SwapChain))
		{
			DX12::Log("[DX12] failed to recreate render targets for new swap chain");
			return;
		}
	}

	ID3D12CommandAllocator* Allocator = WaitForFrame();
	if (!Allocator) return;

	if (!g_SwapChain3)
		SwapChain->QueryInterface(IID_PPV_ARGS(&g_SwapChain3));

	UINT BackBufferIndex = static_cast<UINT>(g_FrameIndex) % g_BufferCount;
	if (g_SwapChain3)
		BackBufferIndex = g_SwapChain3->GetCurrentBackBufferIndex();

	if (BackBufferIndex >= g_BufferCount || !g_BackBuffers[BackBufferIndex]) return;

	Allocator->Reset();
	if (FAILED(g_CommandList->Reset(Allocator, nullptr))) return;

	D3D12_RESOURCE_BARRIER Barrier = {};
	Barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	Barrier.Transition.pResource = g_BackBuffers[BackBufferIndex];
	Barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	Barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
	Barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
	g_CommandList->ResourceBarrier(1, &Barrier);

	ID3D12DescriptorHeap* Heaps[] = { g_SrvHeap };
	g_CommandList->SetDescriptorHeaps(1, Heaps);
	g_CommandList->OMSetRenderTargets(1, &g_RtvHandles[BackBufferIndex], FALSE, nullptr);

	ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_CommandList);

	Barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
	Barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
	g_CommandList->ResourceBarrier(1, &Barrier);

	if (FAILED(g_CommandList->Close())) return;

	ID3D12CommandList* Lists[] = { g_CommandList };
	Queue->ExecuteCommandLists(1, Lists);

	++g_LastSignaledValue;
	if (SUCCEEDED(Queue->Signal(g_Fence, g_LastSignaledValue)))
		g_FenceValues[g_FrameIndex % FramesInFlight] = g_LastSignaledValue;

	g_FrameIndex++;
}

void DX12::ResizeBegin()
{
	if (!g_Active) return;

	WaitForGpu();
	if (ImGui::GetCurrentContext())
		ImGui_ImplDX12_InvalidateDeviceObjects();

	if (g_SwapChain3) { g_SwapChain3->Release(); g_SwapChain3 = nullptr; }
	ReleaseRenderTargets();
}

void DX12::ResizeEnd(IDXGISwapChain* SwapChain)
{
	if (!g_Active) return;

	if (SwapChain)
	{
		DXGI_SWAP_CHAIN_DESC Desc = {};
		if (SUCCEEDED(SwapChain->GetDesc(&Desc)) && Desc.BufferCount > 0 && Desc.BufferCount <= 8)
			g_BufferCount = Desc.BufferCount;

		g_BoundSwapChain = SwapChain;
		if (g_SwapChain3) { g_SwapChain3->Release(); g_SwapChain3 = nullptr; }
		SwapChain->QueryInterface(IID_PPV_ARGS(&g_SwapChain3));

		if (g_BufferCount)
			CreateRenderTargets(SwapChain);
	}

	if (ImGui::GetCurrentContext())
		ImGui_ImplDX12_CreateDeviceObjects();
}

void DX12::Shutdown()
{
	const bool bWasActive = g_Active;
	if (bWasActive)
	{
		WaitForGpu();
		g_Active = false;

		if (ImGui::GetCurrentContext())
			ImGui_ImplDX12_Shutdown();
	}

	g_HookedExecuteTargets[0] = nullptr;
	g_HookedExecuteTargets[1] = nullptr;
	oExecuteCommandLists[0] = nullptr;
	oExecuteCommandLists[1] = nullptr;
	g_InitFailed = false;
	g_RenderDisabled = false;
	g_QueueProbeAttempted = false;
	g_NativeQueueProbeAttempted = false;
	g_QueueWaitFrames = 0;
	g_FrameIndex = 0;
	g_BufferCount = 0;
	g_LastSignaledValue = 0;
	g_SrvNext = 0;
	g_SrvFreeSlots.clear();

	ReleaseRenderTargets();

	if (g_CommandList) { g_CommandList->Release(); g_CommandList = nullptr; }
	for (int i = 0; i < FramesInFlight; i++)
	{
		if (g_Allocators[i]) { g_Allocators[i]->Release(); g_Allocators[i] = nullptr; }
	}
	if (g_Fence) { g_Fence->Release(); g_Fence = nullptr; }
	if (g_FenceEvent) { CloseHandle(g_FenceEvent); g_FenceEvent = nullptr; }
	if (g_RtvHeap) { g_RtvHeap->Release(); g_RtvHeap = nullptr; }
	if (g_SrvHeap) { g_SrvHeap->Release(); g_SrvHeap = nullptr; }
	if (g_SwapChain3) { g_SwapChain3->Release(); g_SwapChain3 = nullptr; }
	g_BoundSwapChain = nullptr;
	if (ID3D12CommandQueue* Queue = g_Queue.exchange(nullptr, std::memory_order_acq_rel)) { Queue->Release(); }
	if (g_Device) { g_Device->Release(); g_Device = nullptr; }
}

bool DX12::SafeInit(HWND Hwnd, IDXGISwapChain* SwapChain)
{
	__try
	{
		return DX12::Init(Hwnd, SwapChain);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		DX12::Log("[DX12] init exception 0x%08X", GetExceptionCode());
		g_InitFailed = true;
		return false;
	}
}

void DX12::SafeRender(IDXGISwapChain* SwapChain)
{
	if (g_RenderDisabled) return;

	__try
	{
		DX12::Render(SwapChain);
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		DX12::Log("[DX12] render exception 0x%08X, overlay disabled", GetExceptionCode());
		g_RenderDisabled = true;
	}
}

void DX12::SafeShutdown()
{
	__try
	{
		DX12::Shutdown();
	}
	__except (EXCEPTION_EXECUTE_HANDLER)
	{
		DX12::Log("[DX12] shutdown exception 0x%08X", GetExceptionCode());
	}
}
