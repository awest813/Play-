#include <cassert>
#include "DirectoryDevice.h"
#include "../Iop_PathUtils.h"
#include "PathDirectoryIterator.h"
#include "StdStream.h"
#include "string_cast.h"

using namespace Iop::Ioman;

template <typename StringType>
Framework::CStdStream* CreateStdStream(const StringType&, const char*);

template <>
Framework::CStdStream* CreateStdStream(const std::string& path, const char* mode)
{
	return new Framework::CStdStream(path.c_str(), mode);
}

template <>
Framework::CStdStream* CreateStdStream(const std::wstring& path, const char* mode)
{
	auto cvtMode = string_cast<std::wstring>(mode);
	return new Framework::CStdStream(path.c_str(), cvtMode.c_str());
}

//Programs stay inside the device's directory: a path that goes above it doesn't work
fs::path CDirectoryDevice::GetHostPath(const char* devicePath)
{
	auto normalPath = fs::path(devicePath).relative_path().lexically_normal();
	if(!normalPath.empty() && (*normalPath.begin() == ".."))
	{
		throw std::runtime_error("Path is outside of the device's directory.");
	}
	return Iop::PathUtils::MakeHostPath(GetBasePath(), devicePath);
}

Framework::CStream* CDirectoryDevice::GetFile(uint32 accessType, const char* devicePath)
{
	auto path = GetHostPath(devicePath);

	//Other flags don't matter here, such as OPEN_FLAG_NOWAIT, used by Midnight Club 3
	const char* mode = "rb";
	if(accessType & OPEN_FLAG_WRONLY)
	{
		bool exists = fs::exists(path);
		if(!exists && !(accessType & OPEN_FLAG_CREAT))
		{
			return nullptr;
		}
		if(accessType & OPEN_FLAG_TRUNC)
		{
			mode = "w+b";
		}
		else if(accessType & OPEN_FLAG_APPEND)
		{
			mode = "a+b";
		}
		else
		{
			//What the file has stays until it's written over
			mode = exists ? "r+b" : "w+b";
		}
	}

	try
	{
		return CreateStdStream(path.native(), mode);
	}
	catch(...)
	{
		return nullptr;
	}
}

DirectoryIteratorPtr CDirectoryDevice::GetDirectory(const char* devicePath)
{
	auto path = GetHostPath(devicePath);
	if(!fs::is_directory(path))
	{
		throw std::runtime_error("Not a directory.");
	}
	return std::make_unique<CPathDirectoryIterator>(path);
}

bool CDirectoryDevice::MakeDirectory(const char* devicePath)
{
	auto path = GetHostPath(devicePath);
	if(fs::exists(path)) return false;
	if(!fs::create_directory(path))
	{
		throw std::runtime_error("Failed to create directory.");
	}
	return true;
}

void CDirectoryDevice::Rename(const char* srcDevicePath, const char* dstDevicePath)
{
	auto srcPath = GetHostPath(srcDevicePath);
	auto dstPath = GetHostPath(dstDevicePath);
	fs::rename(srcPath, dstPath);
}

bool CDirectoryDevice::RemoveFile(const char* devicePath)
{
	auto path = GetHostPath(devicePath);
	if(!fs::exists(path)) return false;
	if(fs::is_directory(path))
	{
		throw std::runtime_error("Not a file.");
	}
	return fs::remove(path);
}

bool CDirectoryDevice::RemoveEmptyDirectory(const char* devicePath)
{
	auto normalPath = fs::path(devicePath).relative_path().lexically_normal();
	if(normalPath.empty() || (normalPath == "."))
	{
		throw std::runtime_error("The device's own directory can't be removed.");
	}
	auto path = GetHostPath(devicePath);
	if(!fs::exists(path)) return false;
	if(!fs::is_directory(path))
	{
		throw std::runtime_error("Not a directory.");
	}
	//Fails if there's something in it, as on a console
	return fs::remove(path);
}
