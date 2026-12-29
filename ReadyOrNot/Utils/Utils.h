#pragma once
#include <atomic>

namespace OverlayWindow
{
	void GetOverlaySize(float& outW, float& outH);
}
// Core utility types and constants
struct Colors
{
	static const ImU32 White = IM_COL32(255, 255, 255, 255);
	static const ImU32 Black = IM_COL32(0, 0, 0, 255);
	static const ImU32 Red = IM_COL32(255, 0, 0, 255);
	static const ImU32 Green = IM_COL32(0, 255, 0, 255);
	static const ImU32 Blue = IM_COL32(0, 0, 255, 255);
	static const ImU32 Yellow = IM_COL32(255, 255, 0, 255);
	static const ImU32 Cyan = IM_COL32(0, 255, 255, 255);
	static const ImU32 Magenta = IM_COL32(255, 0, 255, 255);
	static const ImU32 Gray = IM_COL32(128, 128, 128, 255);
	static const ImU32 Orange = IM_COL32(255, 165, 0, 255);
	static const ImU32 Purple = IM_COL32(128, 0, 128, 255);
	static const ImU32 Pink = IM_COL32(255, 192, 203, 255);
};

enum class ETeam
{
	TEAM_CIVILIAN = 0,
	TEAM_SUSPECT,
	TEAM_SWAT,
	TEAM_MAX
};

// Per-player cheat settings
struct PlayerCheatData
{
	bool GodMode = false;
	bool InfAmmo = false;

	PlayerCheatData() = default;
};

inline std::unordered_map<APlayerCharacter*, PlayerCheatData> PlayerCheatMap;

struct Utils
{
	static UWorld* GetWorldSafe(); // can return nullptr
	static APlayerController* GetPlayerController(); // can return nullptr
	static std::vector<AActor*> GetActorsSnapshot(); // cached copy, ~10 Hz, includes streaming sub-levels
	static unsigned ConvertImVec4toU32(ImVec4 Color);
	static void PrintActors(const char* Exclude);
	static AActor* GetBestTarget(APlayerController* ViewPoint, bool TargetCivs, bool TargetArrested, bool TargetSurrendered, bool TargetDead, float MaxFOV, bool RequiresLOS, std::string TargetBone, bool TargetAll, bool ExcludeTargetSuspects = false);
	static void DrawFOV(float MaxFOV, float Thickness);
	static PlayerCheatData& GetPlayerCheats(APlayerCharacter* Player);
	static bool IsValidActor(AActor* Actor);
	static FVector2D ImVec2ToFVector2D(ImVec2 Vector);
	static void Error(std::string msg);
	static bool IsTargetSuspect(AActor* Actor);
	static bool IsMissionTarget(AActor* Actor);
	static bool IsObjectiveCompletedForActor(AActor* Actor);
	static void CacheObjectives(bool bForce = false);
	static void ClearObjectivesCache();
	static void LogMissionTargetDiagnostics();
	static bool IsInLoadingState();

	static inline std::atomic<bool> bIsLoading{ false };
};

struct Variables
{
	APlayerController* PlayerController = nullptr;
	FMinimalViewInfo* POV = nullptr;
	APawn* Pawn = nullptr;
	ACharacter* Character = nullptr;
	AReadyOrNotCharacter* ReadyOrNotChar = nullptr;
	UWorld* World = nullptr;
	AReadyOrNotGameState* GameState = nullptr;
	ULevel* Level = nullptr;
	ImVec2 ScreenSize;

	Variables() {
		Reset();
	}

	void Reset() {
		this->World = nullptr;
		this->PlayerController = nullptr;
		this->GameState = nullptr;
		this->Pawn = nullptr;
		this->Character = nullptr;
		this->ReadyOrNotChar = nullptr;
		this->Level = nullptr;
		this->POV = nullptr;
	}

	void AutoSetVariables() {
		UWorld* currentWorld = Utils::GetWorldSafe();
		
		// If world is null or changed, reset everything dependent on it
		if (!currentWorld || this->World != currentWorld) {
			if (this->World != currentWorld) {
				// World actually changed - clear stale data
				PlayerCheatMap.clear(); 
				Utils::ClearObjectivesCache();
			}
			this->World = currentWorld;
			this->PlayerController = nullptr;
			this->GameState = nullptr;
			this->Pawn = nullptr;
			this->Character = nullptr;
			this->ReadyOrNotChar = nullptr;
			this->Level = nullptr;
			this->POV = nullptr;
		}

		if (!this->World || !this->World->VTable) 
		{
			Utils::bIsLoading = true;
			return;
		}

		this->Level = this->World->PersistentLevel;

		if (this->World->GameState && this->World->GameState->VTable) {
			if (this->World->GameState->IsA(AReadyOrNotGameState::StaticClass())) {
				this->GameState = static_cast<AReadyOrNotGameState*>(this->World->GameState);
			} else {
				this->GameState = nullptr;
			}
		} else {
			this->GameState = nullptr;
		}

		// Update loading state
		Utils::bIsLoading = Utils::IsInLoadingState();
		if (Utils::bIsLoading) return;

		if (this->GameState)
			Utils::CacheObjectives(false);

		APlayerController* currentPC = Utils::GetPlayerController();
		if (!currentPC || this->PlayerController != currentPC) {
			this->PlayerController = currentPC;
			this->Pawn = nullptr;
			this->Character = nullptr;
			this->ReadyOrNotChar = nullptr;
			this->POV = nullptr;
		}

		if (!this->PlayerController || !this->PlayerController->VTable) return;

		// 4. Update PC dependents (Pawn/Character)
		if (this->PlayerController->Pawn && this->PlayerController->Pawn->VTable) {
			this->Pawn = this->PlayerController->Pawn;
		} else {
			this->Pawn = nullptr;
		}

		if (this->PlayerController->Character && this->PlayerController->Character->VTable) {
			this->Character = this->PlayerController->Character;
			if (this->Character->IsA(AReadyOrNotCharacter::StaticClass())) {
				this->ReadyOrNotChar = static_cast<AReadyOrNotCharacter*>(this->Character);
			} else {
				this->ReadyOrNotChar = nullptr;
			}
		} else {
			this->Character = nullptr;
			this->ReadyOrNotChar = nullptr;
		}

		// 5. Update Camera POV
		if (this->PlayerController->PlayerCameraManager && this->PlayerController->PlayerCameraManager->VTable) {
			this->POV = &this->PlayerController->PlayerCameraManager->CameraCachePrivate.POV;
		} else {
			this->POV = nullptr;
		}

		// Update Screen size (thread-safe; never touch ImGui from GameThread)
		float OverlayW = 0.0f;
		float OverlayH = 0.0f;
		OverlayWindow::GetOverlaySize(OverlayW, OverlayH);
		if (OverlayW > 0.0f && OverlayH > 0.0f)
			ScreenSize = ImVec2(OverlayW, OverlayH);
	}
} inline GVars;
