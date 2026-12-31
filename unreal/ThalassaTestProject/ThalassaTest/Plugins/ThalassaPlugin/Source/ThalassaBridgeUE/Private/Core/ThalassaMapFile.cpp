#include "Core/ThalassaMapFile.h"

#include "HAL/FileManager.h"
#include "Misc/Paths.h"

#include "Core/ThalassaConversions.h"
#include "Core/ThalassaLog.h"

std::optional<thalassa::sim::MapFile> LoadThalassaMapFile(const FString& Path)
{
	std::optional<thalassa::sim::MapFile> File = thalassa::sim::load_map_file(ThalassaConvert::ToStdPath(Path));
	if (!File)
	{
		UE_LOG(LogThalassa, Warning, TEXT("Thalassa: %s is missing or not a valid map file"), *Path);
	}
	return File;
}

bool SaveThalassaMapFile(const FString& Path, const thalassa::sim::MapFile& File)
{
	(void)IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree=*/true);
	if (!thalassa::sim::save_map_file(ThalassaConvert::ToStdPath(Path), File))
	{
		UE_LOG(LogThalassa, Warning, TEXT("Thalassa: cannot write map file %s"), *Path);
		return false;
	}
	return true;
}
