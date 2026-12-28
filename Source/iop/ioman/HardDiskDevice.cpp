#include "HardDiskDevice.h"
#include "PathUtils.h"
#include "../../core/Settings.h"
#include "StringUtils.h"
#include "PathDirectoryDevice.h"
#include "PathDirectoryIterator.h"

using namespace Iop::Ioman;

CHardDiskDevice::CHardDiskDevice()
{
	m_basePath = Play::Settings::Get(Play::Settings::HDD_DIRECTORY);
	//Seems that FFXI needs the "__common" partition to exist and also needs the "Your Saves" directory
	try
	{
		Framework::PathUtils::EnsurePathExists(m_basePath / "__common/Your Saves");
	}
	catch(...)
	{
		//We failed to create it, let's not crash for nothing
	}
}

Framework::CStream* CHardDiskDevice::GetFile(uint32 accessType, const char* devicePath)
{
	auto partitionPath = GetPartitionPath(devicePath);
	if(accessType & OPEN_FLAG_CREAT)
	{
		//Create a new partition
		fs::create_directory(partitionPath);
	}
	else if(!fs::exists(partitionPath))
	{
		return nullptr;
	}
	return new CHardDiskPartition();
}

DirectoryIteratorPtr CHardDiskDevice::GetDirectory(const char* devicePath)
{
	return std::make_unique<CPathDirectoryIterator>(m_basePath);
}

DevicePtr CHardDiskDevice::Mount(const char* devicePath)
{
	auto partitionPath = GetPartitionPath(devicePath);
	if(!fs::exists(partitionPath))
	{
		throw std::runtime_error("Partition doesn't exist.");
	}
	return std::make_shared<CPathDirectoryDevice>(partitionPath);
}

//Paths are a partition's name, then passwords, a size and a file system in games, or only a
//size, or nothing, in homebrew. Partitions are directories: names must stay in the disk's.
fs::path CHardDiskDevice::GetPartitionPath(const char* devicePath) const
{
	auto params = StringUtils::Split(devicePath, ',', true);
	auto partitionName = params.empty() ? std::string() : params[0];
	if(partitionName.empty() || (partitionName == ".") || (partitionName == "..") || (partitionName.find_first_of("/\\:") != std::string::npos))
	{
		throw std::runtime_error("Invalid partition name.");
	}
	return m_basePath / partitionName;
}

//-----------------------------------------------
//CHardDiskPartition

void CHardDiskPartition::Seek(int64, Framework::STREAM_SEEK_DIRECTION)
{
	//Used by FFX
}

uint64 CHardDiskPartition::Read(void*, uint64)
{
	throw std::runtime_error("Not supported.");
}

uint64 CHardDiskPartition::Write(const void*, uint64 size)
{
	//FFX writes to partition (PS2ICON3D?)
	return size;
}

uint64 CHardDiskPartition::Tell()
{
	return 0;
}

bool CHardDiskPartition::IsEOF()
{
	return false;
}
