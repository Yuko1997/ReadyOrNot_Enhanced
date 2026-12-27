#include "pch.h"
#include "Engine.h"

void Cheats::SilentAim(void* FireParams, bool bIsServerOnFire)
{
	if (!CVars.SilentAim) return;
	if (!GVars.ReadyOrNotChar) return;

	AActor* TargetActor =
		Utils::GetBestTarget(
			GVars.PlayerController,
			SilentAimSettings.TargetCivilians,
			SilentAimSettings.TargetArrested,
			SilentAimSettings.TargetSurrendered,
			SilentAimSettings.TargetDead,
			SilentAimSettings.MaxFOV,
			SilentAimSettings.RequiresLOS,
			TextVars.SilentAimBone,
			SilentAimSettings.TargetAll,
			SilentAimSettings.ExcludeTargetSuspects);

	if (!TargetActor) return;

	float RandomValue = UKismetMathLibrary::RandomFloatInRange(0.0f, 100.0f);
	bool bShouldShoot = (RandomValue <= SilentAimSettings.HitChance);
	if (!bShouldShoot) return;

	std::wstring WideString = UtfN::StringToWString(TextVars.SilentAimBone);
	FName BoneName = UKismetStringLibrary::Conv_StringToName(WideString.c_str());

	if (!((AReadyOrNotCharacter*)TargetActor)->Mesh) return;
	FVector TargetLocation = ((AReadyOrNotCharacter*)TargetActor)->Mesh->GetBoneTransform(BoneName, ERelativeTransformSpace::RTS_World).Translation;

	const FVector MuzzleLocation = bIsServerOnFire ?
		static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams)->SpawnLoc :
		static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams)->SpawnLoc;

	const FVector DirectionVec = TargetLocation - MuzzleLocation;
	const double Dist = std::sqrt(DirectionVec.X * DirectionVec.X + DirectionVec.Y * DirectionVec.Y + DirectionVec.Z * DirectionVec.Z);
	if (Dist <= 1e-3)
		return;

	const FVector DirUnit(DirectionVec.X / Dist, DirectionVec.Y / Dist, DirectionVec.Z / Dist);
	const FRotator AimRot = UKismetMathLibrary::Conv_VectorToRotator(DirUnit);

	if (SilentAimSettings.MagicBullet)
	{
		const double OffsetCm = (Dist > 1.0) ? ((Dist * 0.5 < 12.0) ? (Dist * 0.5) : 12.0) : 0.0;
		const FVector NewSpawnLoc(
			TargetLocation.X - DirUnit.X * OffsetCm,
			TargetLocation.Y - DirUnit.Y * OffsetCm,
			TargetLocation.Z - DirUnit.Z * OffsetCm);

		if (bIsServerOnFire)
		{
			auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams);
			P->SpawnLoc = NewSpawnLoc;
			P->Direction = AimRot;
		}
		else
		{
			auto* P = static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams);
			P->SpawnLoc = NewSpawnLoc;
			P->Direction = AimRot;
		}
	}
	else
	{
		if (bIsServerOnFire)
			static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams)->Direction = AimRot;
		else
			static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams)->Direction = AimRot;
	}
}
