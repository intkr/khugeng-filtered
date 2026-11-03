#include "QuestDirectionLibrary.h"

FText UQuestDirectionLibrary::CompassDirectionFromYaw(float WorldYawDegrees, float NorthYawDegrees)
{
	const float Heading = FRotator::ClampAxis(WorldYawDegrees - NorthYawDegrees);
	const int32 Sector = FMath::FloorToInt((Heading + 22.5f) / 45.f) % 8;
	switch (Sector)
	{
	case 0: return NSLOCTEXT("QuestDirection", "North", "북");
	case 1: return NSLOCTEXT("QuestDirection", "NorthEast", "북동");
	case 2: return NSLOCTEXT("QuestDirection", "East", "동");
	case 3: return NSLOCTEXT("QuestDirection", "SouthEast", "남동");
	case 4: return NSLOCTEXT("QuestDirection", "South", "남");
	case 5: return NSLOCTEXT("QuestDirection", "SouthWest", "남서");
	case 6: return NSLOCTEXT("QuestDirection", "West", "서");
	default: return NSLOCTEXT("QuestDirection", "NorthWest", "북서");
	}
}

FText UQuestDirectionLibrary::DirectionBetweenLocations(FVector From, FVector To, float NorthYawDegrees)
{
	const FVector Delta(To.X - From.X, To.Y - From.Y, 0.0);
	if (Delta.IsNearlyZero())
	{
		return NSLOCTEXT("QuestDirection", "Here", "현재 위치 부근");
	}
	return CompassDirectionFromYaw(FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X)), NorthYawDegrees);
}
