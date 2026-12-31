#include "FrontEnd/ThalassaReplayIndex.h"

#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Replay/ThalassaReplaySubsystem.h"

namespace ThalassaReplayIndex
{
	namespace
	{
		FString SidecarPath(const FString& ReplayPath)
		{
			return FPaths::ChangeExtension(ReplayPath, TEXT("json"));
		}
	}

	FString GetDefaultFolder()
	{
		return FPaths::GetPath(UThalassaReplaySubsystem::GetDefaultReplayPath(TEXT("x")));
	}

	FString MakeMatchReplayName(const FDateTime& EndedAt)
	{
		return EndedAt.ToString(TEXT("match_%Y%m%d_%H%M%S"));
	}

	TArray<FThalassaReplayEntry> List(const FString& Folder, int32 MaxEntries)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*.thr")), /*Files=*/true, /*Directories=*/false);
		TArray<FThalassaReplayEntry> Entries;
		Entries.Reserve(Files.Num());
		for (const FString& File : Files)
		{
			FThalassaReplayEntry Entry;
			Entry.Path = FPaths::ConvertRelativePathToFull(Folder / File);
			Entry.Name = FPaths::GetBaseFilename(File);
			const FFileStatData Stat = IFileManager::Get().GetStatData(*Entry.Path);
			Entry.SizeBytes = Stat.FileSize;
			// File times are UTC; the list shows local time like the summaries.
			Entry.Modified = Stat.ModificationTime + (FDateTime::Now() - FDateTime::UtcNow());
			FThalassaReplaySidecar Sidecar;
			if (ReadSidecar(Entry.Path, Sidecar))
			{
				Entry.bHasSummary = true;
				Entry.Summary = Sidecar.Summary;
				Entry.MapPackage = Sidecar.MapPackage;
			}
			Entries.Add(MoveTemp(Entry));
		}
		// Newest first; equal times by name so the order is stable.
		Entries.Sort([](const FThalassaReplayEntry& A, const FThalassaReplayEntry& B)
		{
			return A.Modified != B.Modified ? A.Modified > B.Modified : A.Name < B.Name;
		});
		if (MaxEntries > 0 && Entries.Num() > MaxEntries)
		{
			Entries.SetNum(MaxEntries);
		}
		return Entries;
	}

	bool WriteSidecar(const FString& ReplayPath, const FString& MapPackage, const FThalassaMatchSummary& Summary)
	{
		FThalassaReplaySidecar Sidecar;
		Sidecar.MapPackage = MapPackage;
		Sidecar.Summary = Summary;
		FString Json;
		return FJsonObjectConverter::UStructToJsonObjectString(Sidecar, Json) &&
			FFileHelper::SaveStringToFile(Json, *SidecarPath(ReplayPath), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	bool ReadSidecar(const FString& ReplayPath, FThalassaReplaySidecar& OutSidecar)
	{
		FString Json;
		if (!FFileHelper::LoadFileToString(Json, *SidecarPath(ReplayPath)))
		{
			return false;
		}
		FThalassaReplaySidecar Read;
		if (!FJsonObjectConverter::JsonObjectStringToUStruct(Json, &Read) || Read.Version != FThalassaReplaySidecar::kVersion)
		{
			return false;
		}
		OutSidecar = MoveTemp(Read);
		return true;
	}
}
