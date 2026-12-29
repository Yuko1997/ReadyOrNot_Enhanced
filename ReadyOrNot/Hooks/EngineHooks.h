#pragma once
#include <windows.h>

DWORD MainThread(HMODULE hModule);
void TickGameThreadFrame();
void TickOverlayFrame();
