#include "Core/ThalassaNavMapFile.h"
#include "Core/ThalassaLog.h"

#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"

std::shared_ptr<const thalassa::sim::nav::NavMap> LoadThalassaNavMapFile(const FString& Path)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path))
	{
		UE_LOG(LogThalassa, Warning, TEXT("Thalassa: cannot read nav map file %s"), *Path);
		return nullptr;
	}
	auto Map = thalassa::sim::nav::NavMap::deserialize(
		std::span<const std::byte>(reinterpret_cast<const std::byte*>(Bytes.GetData()), static_cast<size_t>(Bytes.Num())));
	if (!Map)
	{
		UE_LOG(LogThalassa, Warning, TEXT("Thalassa: %s is not a valid nav map"), *Path);
	}
	return Map;
}
