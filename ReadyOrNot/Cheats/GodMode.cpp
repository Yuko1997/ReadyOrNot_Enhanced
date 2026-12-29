#include "pch.h"
#include <Windows.h>

#include "Cheats.h"
#include "Utils/Utils.h"
#include "Hooks/DX12Backend.hpp"
#include "ReadyOrNot_SDK/SDK/ReadyOrNot_classes.hpp"

using namespace SDK;

namespace
{
	bool g_LocalGodModeModified = false;

	bool SafeRestoreLocalGodModePod(APlayerController* PC, APlayerCharacter* RONC, bool* OutRestored)
	{
		if (OutRestored) *OutRestored = false;
		if (!PC || !RONC)
			return false;
		__try
		{
			if (IsBadReadPtr(PC, sizeof(void*)) || !PC->VTable ||
				IsBadReadPtr(RONC, sizeof(void*)) || !RONC->VTable ||
				!Utils::IsValidActor(RONC))
				return false;

			if (!RONC->bGodMode)
				return true;

			if (PC->HasAuthority())
			{
				RONC->Server_ToggleGodMode();
				RONC->bGodMode = false;
			}
			else
			{
				RONC->ToggleGodMode();
			}
			if (OutRestored) *OutRestored = true;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void SafeRestoreTeammateCheatPod(APlayerCharacter* Player, bool bRestoreGod, bool bRestoreInfAmmo, bool* OutGodRestored, bool* OutAmmoRestored)
	{
		if (OutGodRestored) *OutGodRestored = false;
		if (OutAmmoRestored) *OutAmmoRestored = false;
		if (!Player)
			return;
		__try
		{
			if (!Utils::IsValidActor(Player))
				return;

			if (bRestoreGod && Player->bGodMode)
			{
				Player->bGodMode = false;
				if (OutGodRestored) *OutGodRestored = true;
			}

			if (bRestoreInfAmmo)
			{
				ABaseMagazineWeapon* Gun = Player->GetEquippedWeapon();
				if (Gun && Utils::IsValidActor(Gun) && Gun->bInfiniteAmmo)
				{
					Gun->bInfiniteAmmo = false;
					if (OutAmmoRestored) *OutAmmoRestored = true;
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}
}

void Cheats::ToggleGodMode() {
	if (!GVars.PlayerController) return;
	if (!GVars.ReadyOrNotChar) return;
	if (!GVars.ReadyOrNotChar->IsA(APlayerCharacter::StaticClass())) return;
	auto* RONC = static_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	if (RONC->bGodMode != CVars.GodMode)
	{
		if (GVars.PlayerController->HasAuthority())
		{
			RONC->Server_ToggleGodMode();
		}
		else
			RONC->ToggleGodMode();
	}
	g_LocalGodModeModified = CVars.GodMode;
}

void Cheats::RestoreGodModeOnGameThread()
{
	int LocalRestored = 0;
	int TeammateGodRestored = 0;
	int TeammateAmmoRestored = 0;

	if ((g_LocalGodModeModified || CVars.GodMode) &&
		GVars.PlayerController && GVars.ReadyOrNotChar &&
		GVars.ReadyOrNotChar->IsA(APlayerCharacter::StaticClass()))
	{
		bool bRestored = false;
		if (SafeRestoreLocalGodModePod(GVars.PlayerController, static_cast<APlayerCharacter*>(GVars.ReadyOrNotChar), &bRestored) && bRestored)
			LocalRestored = 1;
	}
	g_LocalGodModeModified = false;

	for (auto& Pair : PlayerCheatMap)
	{
		bool bGod = false;
		bool bAmmo = false;
		SafeRestoreTeammateCheatPod(Pair.first, Pair.second.GodMode, Pair.second.InfAmmo, &bGod, &bAmmo);
		if (bGod) ++TeammateGodRestored;
		if (bAmmo) ++TeammateAmmoRestored;
	}
	PlayerCheatMap.clear();

	if (LocalRestored || TeammateGodRestored || TeammateAmmoRestored)
	{
		DX12::Log("[UnloadRestore][GodMode] local=%d teammatesGod=%d teammatesAmmo=%d",
			LocalRestored, TeammateGodRestored, TeammateAmmoRestored);
	}
}
