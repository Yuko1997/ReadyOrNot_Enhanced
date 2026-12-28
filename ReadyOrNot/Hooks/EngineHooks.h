#pragma once
#include <windows.h>

DWORD MainThread(HMODULE hModule);
void TickGameThreadFrame(bool bFromDrawHUD);
void TickOverlayFrame();
