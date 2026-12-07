
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UGCPartitionHashGrid.generated.h"

UENUM()
enum class EUGCHashGridMode : uint8
{
	UGC2dGrid    UMETA(DisplayName = "UGC2dGrid"),

	UGC3dGrid   UMETA(DisplayName = "UGC3dGrid"),
};

USTRUCT()
struct FUGCSetting
{
	GENERATED_BODY()
	UPROPERTY(EditAnywhere, meta = (ClampMin = 1), Category = "Setting")
	int32 MaxSpawnPerTick = 10;

	UPROPERTY(EditAnywhere, meta = (ClampMin = 1), Category = "Setting")
	int32 MaxDespawnPerTick = 50;

	UPROPERTY(EditAnywhere, meta = (ClampMin = 0), Category = "Setting")
	float MaxSpawnTimePerTick = 0.01f;

	FUGCSetting() = default;

	static const FUGCSetting GetDefault()
	{
		FUGCSetting UGCSetting;
		UGCSetting.MaxSpawnPerTick = 30;
		UGCSetting.MaxDespawnPerTick = 50;
		UGCSetting.MaxSpawnTimePerTick = 2.f;
		return UGCSetting;
	}

	static const FUGCSetting GetLoading()
	{
		FUGCSetting UGCSetting;
		UGCSetting.MaxSpawnPerTick = 150;
		UGCSetting.MaxDespawnPerTick = 200;
		UGCSetting.MaxSpawnTimePerTick = 5.f;
		return UGCSetting;
	}
};

USTRUCT()
struct FUGCHashGridDesc
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Grid Description")
	EUGCHashGridMode GridMode = EUGCHashGridMode::UGC2dGrid;

	UPROPERTY(EditAnywhere, Category = "Grid Description")
	FName GridName = NAME_None;

	UPROPERTY(EditAnywhere, meta = (ClampMin = 50, ForceUnits = "cm"), Category = "Grid Description")
	float SectorSize = 4000.f;

	UPROPERTY(EditAnywhere, meta = (ClampMin = 100, ForceUnits = "cm"), Category = "Grid Description")
	float MaxRange = 12000.f;

	UPROPERTY(EditAnywhere, meta = (ClampMin = 0.01, ForceUnits = "s"), Category = "Grid Description")
	float OutRangeHysteresis = 0.1f;

	FUGCHashGridDesc() = default;
	static const FUGCHashGridDesc MainGrid()
	{
		FUGCHashGridDesc GridDescription;
		GridDescription.GridName = "Normal";
		return GridDescription;
	}
	bool Is3dGrid() const { return GridMode == EUGCHashGridMode::UGC3dGrid; }
};

USTRUCT()
struct FUGCHashSectorKey
{
	GENERATED_BODY()

public:
	int64 X = 0;
	int64 Y = 0;
	int64 Z = 0;
	FName GridName = NAME_None;

	FUGCHashSectorKey() = default;
	FUGCHashSectorKey(const FVector& Location, float InSectorSize, FName InGridName, bool InUseZHash = false)
	{
		GridName = InGridName;
		SectorSize = InSectorSize;
		bUseZHash = InUseZHash;

		const FVector SimplifiedLocation = (Location + (SectorSize * 0.5f)) / SectorSize;
		X = FMath::FloorToInt(SimplifiedLocation.X);
		Y = FMath::FloorToInt(SimplifiedLocation.Y);
		Z = FMath::FloorToInt(SimplifiedLocation.Z);
	}
	FVector GetLocation() const { return FVector(X * SectorSize, Y * SectorSize, Z * SectorSize); }

	FORCEINLINE bool operator==(const FUGCHashSectorKey& Other) const
	{
		if (bUseZHash)
		{
			return X == Other.X && Y == Other.Y && Z == Other.Z;
		}
		else
		{
			return X == Other.X && Y == Other.Y;
		}
	}
	friend uint32 GetTypeHash(const FUGCHashSectorKey& SectorKey)
	{
		uint32 Hash = HashCombineFast(SectorKey.X, SectorKey.Y);
		if (SectorKey.bUseZHash) Hash = HashCombineFast(Hash, SectorKey.Z);
		return Hash;
	}

private:
	float SectorSize = 0.f;
	bool bUseZHash = false;
};

USTRUCT()
struct FUGCSimpleGrid
{
	GENERATED_BODY()

	FUGCSimpleGrid() = default;
	FUGCSimpleGrid(float InSize, FName InGridName) : Size(InSize), GridName(InGridName){};

	float Size = 8000;
	FName GridName = NAME_None;
};

template<typename InElementType>
struct TUGCHashGrid
{
private:
	struct TGridSector
	{
		TArray<InElementType> GridElement;

		FVector Origin;
		FVector Extent;

		TGridSector() {}
	};

public:
	FUGCHashGridDesc GridDescription;

public:
	TUGCHashGrid(const FUGCHashGridDesc& InGridDesc) :
		GridDescription(InGridDesc)
	{
		PrecomputeSectorOffsets();
	}
	FUGCHashSectorKey AddElement(const FVector& Location, const InElementType& InElement)
	{
		const FUGCHashSectorKey SectorKey = CreateSectorKey(Location);
		TGridSector& GridSector = SectorMap.FindOrAdd(SectorKey, TGridSector());
		GridSector.GridElement.Add(InElement);
		return SectorKey;
	}
	void RemoveElement(const FUGCHashSectorKey& SectorKey, const InElementType& InElement)
	{
		TGridSector* GridSectorPtr = SectorMap.Find(SectorKey);
		if (!GridSectorPtr) return;

		TGridSector& GridSector = *GridSectorPtr;
		GridSector.GridElement.Remove(InElement);
		if (GridSector.GridElement.IsEmpty())
		{
			SectorMap.Remove(SectorKey);
		}
	}
	void ExtractElements(TArray<InElementType>& OutElements, const TArray<FVector>& Origins)
	{
		ActiveSectorKeys.Empty();

		for (const FVector& Origin : Origins)
		{
			const FVector OrigingSnap = Origin.GridSnap(GridDescription.SectorSize);
			const double MaxRangeSquare = FMath::Square(GridDescription.MaxRange);
			for (const FVector& Location : SectorOffsets)
			{
				const FVector NewLocation = OrigingSnap + Location;
				const double DistanceSquare = GridDescription.Is3dGrid() ? FVector::DistSquared(Origin, NewLocation) :
					FVector::DistSquared2D(Origin, NewLocation);
				if (DistanceSquare <= MaxRangeSquare)
				{
					ActiveSectorKeys.Add(CreateSectorKey(NewLocation));
				}
			}
		}

		if (GetSectorCount() > 0)
		{
			for (const FUGCHashSectorKey& SectorKey : ActiveSectorKeys)
			{
				TGridSector GridSector;
				SectorMap.RemoveAndCopyValue(SectorKey, GridSector);
				OutElements.Append(GridSector.GridElement);
			}
		}
	}
	bool IsLocationWithinGridRadius(const FVector& Location) const
	{
		const FUGCHashSectorKey SectorKey = CreateSectorKey(Location);
		return ActiveSectorKeys.Contains(SectorKey);
	}

	int32 GetSectorCount() const { return SectorMap.Num(); }
	int32 GetElementCount() const
	{
		int32 Count = 0;
		for (const auto& Pair : SectorMap)
		{
			Count += Pair.Value.GridElement.Num();
		}
		return Count;
	}
	TArray<FVector> GetCacheLocations()
	{
		TArray<FVector> Locations;
		for (const FUGCHashSectorKey& SectorKey : ActiveSectorKeys)
		{
			Locations.Add(SectorKey.GetLocation());
		}
		return Locations;
	}

private:
	TMap<FUGCHashSectorKey, TGridSector> SectorMap;
	TArray<FVector> SectorOffsets;

	TSet<FUGCHashSectorKey> ActiveSectorKeys;

private:
	void PrecomputeSectorOffsets()
	{
		int32 numCells = FMath::CeilToInt32(GridDescription.MaxRange / GridDescription.SectorSize);
		int32 zStart = GridDescription.Is3dGrid() ? -numCells : 0;
		int32 zEnd = GridDescription.Is3dGrid() ? numCells : 0;

		for (int32 x = -numCells; x <= numCells; ++x) {
			for (int32 y = -numCells; y <= numCells; ++y) {
				for (int32 z = zStart; z <= zEnd; ++z) {
					FVector offset(x * GridDescription.SectorSize, y * GridDescription.SectorSize, z * GridDescription.SectorSize);
					SectorOffsets.Add(offset);
				}
			}
		}
	}
	FUGCHashSectorKey CreateSectorKey(const FVector& Location) const
	{
		return FUGCHashSectorKey(Location, GridDescription.SectorSize, GridDescription.GridName, GridDescription.Is3dGrid());
	}
};


template<typename InElementType>
struct TUGCHashGridManager
{
public:
	TUGCHashGridManager(const TArray<FUGCHashGridDesc>& UGCHashGridDescList)
	{
		TArray<FUGCHashGridDesc> GridDescriptions = UGCHashGridDescList;
		if (GridDescriptions.IsEmpty())
		{
			GridDescriptions.Add(FUGCHashGridDesc::MainGrid());
		}

		for (const FUGCHashGridDesc& UGCHashGridDesc : GridDescriptions)
		{
			const FName GridName = UGCHashGridDesc.GridName;
			if (DefaultGridName == NAME_None) DefaultGridName = GridName;

			if (!UGCGrids.Contains(GridName))
			{
				UGCGrids.Add(GridName, MakeShared<TUGCHashGrid<InElementType>>(UGCHashGridDesc));
				SimpleInfo.Add(FUGCSimpleGrid(UGCHashGridDesc.SectorSize, GridName));
			}
		}
		SimpleInfo.Sort([](const FUGCSimpleGrid& A, const FUGCSimpleGrid& B) {return A.Size < B.Size;});
	}
	void Add(const FName& GridName, const FVector& Location, const InElementType& InElement)
	{
		TUGCHashGrid<InElementType>& UGCGrid = FindGridByName(GridName);
		const FUGCHashSectorKey SectorKey = UGCGrid.AddElement(Location, InElement);
		ElementToSectorKeyMap.Add(InElement, SectorKey);
	}
	void Remove(const InElementType& InElement)
	{
		FUGCHashSectorKey SectorKey;
		if (ElementToSectorKeyMap.RemoveAndCopyValue(InElement, SectorKey))
		{
			TUGCHashGrid<InElementType>& UGCGrid = FindGridByName(SectorKey.GridName);
			UGCGrid.RemoveElement(SectorKey, InElement);
		}
	}
	TArray<InElementType> GetElements()
	{
		TArray<InElementType> Elements;
		ElementToSectorKeyMap.GetKeys(Elements);
		return Elements;
	}
	void ExtractElementsInRange(TArray<InElementType>& OutElements, const TArray<FVector>& Origins)
	{
		OutElements.Empty();
		for (const auto& Pair : UGCGrids)
		{
			Pair.Value->ExtractElements(OutElements, Origins);
		}

		for (const InElementType& Element : OutElements)
		{
			ElementToSectorKeyMap.Remove(Element);
		}

	}

	FUGCHashGridDesc GetGridDesciption(const FName& GridName) const { return FindGridByName(GridName).GridDescription; }
	TArray<TSharedPtr<TUGCHashGrid<InElementType>>> GetGrids() const
	{
		TArray<TSharedPtr<TUGCHashGrid<InElementType>>> Grids;
		for (const auto& Grid : UGCGrids)
		{
			Grids.Add(Grid.Value);
		}
		return Grids;
	}
	bool IsLocationWithinGridRadius(const FName& GridName, const FVector& Location) const
	{
		const TUGCHashGrid<InElementType>& Grid = FindGridByName(GridName);
		return Grid.IsLocationWithinGridRadius(Location);
	}

	int32 GetGridCount() const
	{
		return UGCGrids.Num();
	}
	int32 GetSectorCount() const
	{
		int32 Count = 0;
		for (const auto& Pair : UGCGrids)
		{
			Count += Pair.Value.Get()->GetSectorCount();
		}
		return Count;
	}
	int32 GetElementCount() const
	{
		int32 Count = 0;
		for (const auto& Pair : UGCGrids)
		{
			Count += Pair.Value.Get()->GetElementCount();
		}
		return Count;
	}

	FName FindGridBySize(const float Size, const int32 Multiple) const
	{
		check(!SimpleInfo.IsEmpty());
		for (int i = 0; i < SimpleInfo.Num(); ++i)
		{
				if (Size <= SimpleInfo[i].Size/Multiple)
			{
				return SimpleInfo[i].GridName;
			}
		}
		return SimpleInfo[SimpleInfo.Num()-1].GridName;
	}

private:
	TMap<FName, TSharedPtr<TUGCHashGrid<InElementType>>> UGCGrids;
	TMap<InElementType, FUGCHashSectorKey> ElementToSectorKeyMap;
	TArray<FUGCSimpleGrid> SimpleInfo;

	FName DefaultGridName = NAME_None;

private:
	TUGCHashGrid<InElementType>& FindGridByName(const FName& GridName) const
	{
		check(!UGCGrids.IsEmpty());

		if (const TSharedPtr<TUGCHashGrid<InElementType>>* HashGrid = UGCGrids.Find(GridName))
		{
			return **HashGrid;
		}
		return **UGCGrids.Find(DefaultGridName);
	}
};
