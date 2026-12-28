#include "pch.h"
#include "DX12Backend.hpp"
#include <cstdio>
#include <cstdarg>
#include <mutex>

namespace
{
	std::mutex g_LogMutex;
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
