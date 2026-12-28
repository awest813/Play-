#include <cstring>
#include <stdexcept>
#include <cctype>

#include "StdStream.h"
#include "xml/Utils.h"
#include "std_experimental_map.h"

#include "Iop_Ioman.h"
#include "IopBios.h"
#include "AppConfig.h"
#include "Log.h"
#include "../states/XmlStateFile.h"
#include "ioman/PathDirectoryDevice.h"

using namespace Iop;

#define LOG_NAME "iop_ioman"

#define STATE_FILES_FILENAME ("iop_ioman/files.xml")
#define STATE_FILES_FILESNODE "Files"
#define STATE_FILES_FILENODE "File"
#define STATE_FILES_FILENODE_IDATTRIBUTE ("Id")
#define STATE_FILES_FILENODE_PATHATTRIBUTE ("Path")
#define STATE_FILES_FILENODE_FLAGSATTRIBUTE ("Flags")
#define STATE_FILES_FILENODE_DESCPTRATTRIBUTE ("DescPtr")
#define STATE_FILES_FILENODE_POSITIONATTRIBUTE ("Position")

#define STATE_USERDEVICES_FILENAME ("iop_ioman/userdevices.xml")
#define STATE_USERDEVICES_DEVICESNODE "Devices"
#define STATE_USERDEVICES_DEVICENODE "Device"
#define STATE_USERDEVICES_DEVICENODE_NAMEATTRIBUTE ("Name")
#define STATE_USERDEVICES_DEVICENODE_DESCPTRATTRIBUTE ("DescPtr")

#define STATE_MOUNTEDDEVICES_FILENAME ("iop_ioman/mounteddevices.xml")
#define STATE_MOUNTEDDEVICES_DEVICESNODE "Devices"
#define STATE_MOUNTEDDEVICES_DEVICENODE "Device"
#define STATE_MOUNTEDDEVICES_DEVICENODE_NAMEATTRIBUTE ("Name")
#define STATE_MOUNTEDDEVICES_DEVICENODE_PATHATTRIBUTE ("Path")

#define PREF_IOP_FILEIO_STDLOGGING ("iop.fileio.stdlogging")

#define FUNCTION_WRITE "Write"
#define FUNCTION_CHSTAT "ChStat"
#define FUNCTION_ADDDRV "AddDrv"
#define FUNCTION_DELDRV "DelDrv"
#define FUNCTION_RENAME "Rename"
#define FUNCTION_FORMAT "Format"
#define FUNCTION_MOUNT "Mount"
#define FUNCTION_UMOUNT "Umount"
#define FUNCTION_SEEK64 "Seek64"
#define FUNCTION_DEVCTL "DevCtl"

/** No such file or directory */
#define ERROR_ENOENT 2
/** Invalid file handle */
#define ERROR_EBADF 9
#define ERROR_ENOMEM 12
#define ERROR_EBUSY 16
#define ERROR_EEXIST 17
/** What IOMANX says for functions a device doesn't have */
#define ERROR_EUNSUP 48

//Ref: https://github.com/ps2homebrew/Open-PS2-Loader/blob/master/modules/iopcore/common/cdvdman.h
#define DEVCTL_CDVD_READCLOCK 0x430C
#define DEVCTL_CDVD_GETERROR 0x4320
#define DEVCTL_CDVD_STATUS 0x4322
#define DEVCTL_CDVD_DISKREADY 0x4325

#define DEVCTL_HDD_STATUS 0x4807
#define DEVCTL_HDD_MAXSECTOR 0x4801
#define DEVCTL_HDD_TOTALSECTOR 0x4802
#define DEVCTL_HDD_FREESECTOR 0x480A

#define DEVCTL_PFS_ZONESIZE 0x5001
#define DEVCTL_PFS_ZONEFREE 0x5002

static std::string RightTrim(std::string inputString)
{
	auto nonSpaceEnd = std::find_if(inputString.rbegin(), inputString.rend(), [](int ch) { return !std::isspace(ch); });
	inputString.erase(nonSpaceEnd.base(), inputString.end());
	return inputString;
}

struct PATHINFO
{
	std::string deviceName;
	std::string devicePath;
};

static PATHINFO SplitPath(const char* path)
{
	std::string fullPath(path);
	auto position = fullPath.find(':');
	if(position == std::string::npos)
	{
		throw std::runtime_error("Invalid path.");
	}
	PATHINFO result;
	result.deviceName = std::string(fullPath.begin(), fullPath.begin() + position);
	result.devicePath = std::string(fullPath.begin() + position + 1, fullPath.end());
	//Some games (Street Fighter EX3) provide paths with trailing spaces
	result.devicePath = RightTrim(result.devicePath);
	return result;
}

CIoman::CIoman(CIopBios& bios, uint8* ram)
    : m_bios(bios)
    , m_ram(ram)
    , m_nextFileHandle(3)
{
	CAppConfig::GetInstance().RegisterPreferenceBoolean(PREF_IOP_FILEIO_STDLOGGING, false);

	//Insert standard files if requested.
	if(CAppConfig::GetInstance().GetPreferenceBoolean(PREF_IOP_FILEIO_STDLOGGING)
#ifdef DEBUGGER_INCLUDED
	   || true
#endif
	)
	{
		try
		{
			auto stdoutPath = CAppConfig::GetInstance().GetBasePath() / "ps2_stdout.txt";
			auto stderrPath = CAppConfig::GetInstance().GetBasePath() / "ps2_stderr.txt";

			m_files[FID_STDOUT] = FileInfo{new Framework::CStdStream(fopen(stdoutPath.string().c_str(), "ab"))};
			m_files[FID_STDERR] = FileInfo{new Framework::CStdStream(fopen(stderrPath.string().c_str(), "ab"))};
		}
		catch(...)
		{
			//Humm, some error occured when opening these files...
		}
	}
}

CIoman::~CIoman()
{
	m_files.clear();
	m_devices.clear();
}

void CIoman::PrepareThunk()
{
	if(m_thunkPtr != 0) return;

	//Calls a user device's function (in T1), then passes a value (in T0, usually
	//the file handle) and the function's result to a BIOS syscall (its number is in
	//T2), which gives the result to return
	static const uint32 thunkSize = 0x40;
	m_thunkPtr = m_bios.GetSysmem()->AllocateMemory(thunkSize, 0, 0);

	//The function can use the first 16 bytes to keep its parameters
	static const int16 stackAlloc = 0x20;
	static const int16 raOffset = 0x10;
	static const int16 finishArgOffset = 0x14;
	static const int16 finishSyscallOffset = 0x18;

	CMIPSAssembler assembler(reinterpret_cast<uint32*>(m_ram + m_thunkPtr));

	assembler.ADDIU(CMIPS::SP, CMIPS::SP, -stackAlloc);
	assembler.SW(CMIPS::RA, raOffset, CMIPS::SP);
	assembler.SW(CMIPS::T0, finishArgOffset, CMIPS::SP);
	assembler.SW(CMIPS::T2, finishSyscallOffset, CMIPS::SP);

	assembler.JALR(CMIPS::T1);
	assembler.NOP();

	assembler.LW(CMIPS::A0, finishArgOffset, CMIPS::SP);
	assembler.ADDU(CMIPS::A1, CMIPS::V0, CMIPS::R0);
	assembler.LW(CMIPS::V0, finishSyscallOffset, CMIPS::SP);
	assembler.SYSCALL();

	assembler.LW(CMIPS::RA, raOffset, CMIPS::SP);
	assembler.JR(CMIPS::RA);
	assembler.ADDIU(CMIPS::SP, CMIPS::SP, stackAlloc);

	assert((assembler.GetProgramSize() * 4) <= thunkSize);
}

void CIoman::RunThunk(CMIPS& context, uint32 methodPtr, uint32 finishSyscall, uint32 finishArg)
{
	PrepareThunk();
	context.m_State.nPC = m_thunkPtr;
	context.m_State.nGPR[CMIPS::T0].nV0 = finishArg;
	context.m_State.nGPR[CMIPS::T1].nV0 = methodPtr;
	context.m_State.nGPR[CMIPS::T2].nV0 = finishSyscall;
}

int32 CIoman::AllocateUserDeviceFile(uint32 devicePtr, uint32 unit, uint32 mode)
{
	uint32 descPtr = m_bios.GetSysmem()->AllocateMemory(sizeof(USERDEVICEFILE), 0, 0);
	if(descPtr == 0)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: No memory left for a file.\r\n", __FUNCTION__);
		return -ERROR_ENOMEM;
	}
	auto userFile = reinterpret_cast<USERDEVICEFILE*>(m_ram + descPtr);
	memset(userFile, 0, sizeof(USERDEVICEFILE));
	userFile->file.devicePtr = devicePtr;
	userFile->file.unit = unit;
	userFile->file.mode = mode;
	int32 handle = AllocateFileHandle();
	m_files[handle].descPtr = descPtr;
	return handle;
}

void CIoman::ReleaseUserDeviceFile(int32 handle)
{
	if(m_files.find(handle) == std::end(m_files)) return;
	uint32 descPtr = GetUserDeviceFileDescPtr(handle);
	if(descPtr != 0)
	{
		m_bios.GetSysmem()->FreeMemory(descPtr);
	}
	FreeFileHandle(handle);
}

int32 CIoman::FinishUserDeviceOpen(int32 handle, int32 result)
{
	//The device's open failed: the handle and its descriptor go
	if(result < 0)
	{
		ReleaseUserDeviceFile(handle);
		return result;
	}
	return handle;
}

int32 CIoman::FinishUserDeviceClose(int32 handle, int32 result)
{
	ReleaseUserDeviceFile(handle);
	return result;
}

//Devices describe files as IOMAN or IOMANX do, whichever they're made for, and programs
//expect what the one they called does: the type and permissions are at different places.

static uint32 ConvertModeToExtended(uint32 mode)
{
	uint32 result = 0;
	if(mode & 0x20) result |= 0x1000; //Directory
	if(mode & 0x10) result |= 0x2000; //File
	if(mode & 0x08) result |= 0x4000; //Link
	//The same permissions for the owner, the group and others
	result |= (mode & 0x07) * 0111;
	return result;
}

static uint32 ConvertModeFromExtended(uint32 mode)
{
	uint32 result = 0;
	switch(mode & 0xF000)
	{
	case 0x1000:
		result |= 0x20;
		break;
	case 0x2000:
		result |= 0x10;
		break;
	case 0x4000:
		result |= 0x08;
		break;
	}
	result |= (mode | (mode >> 3) | (mode >> 6)) & 0x07;
	return result;
}

static void ConvertStat(uint8* output, bool outputIsExtended, const uint8* input, bool inputIsExtended)
{
	Ioman::STATEX stat = {};
	memcpy(&stat, input, inputIsExtended ? sizeof(Ioman::STATEX) : sizeof(Ioman::STAT));
	if(inputIsExtended != outputIsExtended)
	{
		stat.mode = outputIsExtended ? ConvertModeToExtended(stat.mode) : ConvertModeFromExtended(stat.mode);
	}
	memcpy(output, &stat, outputIsExtended ? sizeof(Ioman::STATEX) : sizeof(Ioman::STAT));
}

int32 CIoman::FinishUserDeviceDread(int32 handle, int32 result)
{
	if((result >= 0) && IsUserDeviceFileHandle(handle))
	{
		auto userFile = GetUserDeviceFile(handle);
		bool inputIsExtended = IsExtendedUserDevice(handle);
		bool outputIsExtended = (userFile->outputIsExtended != 0);
		auto input = userFile->buffer;
		auto output = m_ram + userFile->outputPtr;
		auto inputName = input + (inputIsExtended ? offsetof(Ioman::DIRENTRYEX, name) : offsetof(Ioman::DIRENTRY, name));
		auto outputName = output + (outputIsExtended ? offsetof(Ioman::DIRENTRYEX, name) : offsetof(Ioman::DIRENTRY, name));
		ConvertStat(output, outputIsExtended, input, inputIsExtended);
		memcpy(outputName, inputName, Ioman::DIRENTRY::NAME_SIZE);
	}
	return result;
}

int32 CIoman::FinishUserDeviceGetStat(int32 handle, int32 result)
{
	if((result >= 0) && IsUserDeviceFileHandle(handle))
	{
		auto userFile = GetUserDeviceFile(handle);
		ConvertStat(m_ram + userFile->outputPtr, userFile->outputIsExtended != 0, userFile->buffer, IsExtendedUserDevice(handle));
	}
	ReleaseUserDeviceFile(handle);
	return result;
}

int32 CIoman::FinishAddDrv(uint32 devicePtr, int32 result)
{
	if(result >= 0) return 0;

	CLog::GetInstance().Warn(LOG_NAME, "A device's initialization failed (%d): it's not added.\r\n", result);
	std::experimental::erase_if(m_userDevices, [&](const auto& devicePair) { return devicePair.second == devicePtr; });
	return -1;
}

std::string CIoman::GetId() const
{
	return "ioman";
}

std::string CIoman::GetFunctionName(unsigned int functionId) const
{
	switch(functionId)
	{
	case 4:
		return "open";
		break;
	case 5:
		return "close";
		break;
	case 6:
		return "read";
		break;
	case 7:
		return FUNCTION_WRITE;
		break;
	case 8:
		return "seek";
		break;
	case 9:
		return "ioctl";
		break;
	case 10:
		return "remove";
		break;
	case 11:
		return "mkdir";
		break;
	case 12:
		return "rmdir";
		break;
	case 13:
		return "dopen";
		break;
	case 14:
		return "dclose";
		break;
	case 15:
		return "dread";
		break;
	case 16:
		return "getstat";
		break;
	case 17:
		return FUNCTION_CHSTAT;
		break;
	case 20:
		return FUNCTION_ADDDRV;
		break;
	case 21:
		return FUNCTION_DELDRV;
		break;
	case 25:
		return FUNCTION_RENAME;
		break;
	case 31:
		return FUNCTION_DEVCTL;
		break;
	default:
		return "unknown";
		break;
	}
}

void CIoman::RegisterDevice(const char* name, const Ioman::DevicePtr& device)
{
	m_devices[name] = device;
}

uint32 CIoman::Open(uint32 flags, const char* path)
{
	CLog::GetInstance().Print(LOG_NAME, "Open(flags = 0x%08X, path = '%s');\r\n", flags, path);

	int32 handle = PreOpen(flags, path);
	if(handle < 0)
	{
		return handle;
	}

	if(IsUserDeviceFileHandle(handle))
	{
		//Only a program on the IOP can call the device's functions
		CLog::GetInstance().Warn(LOG_NAME, "%s: '%s' is on a device added by a module, which can't be opened from here.\r\n", __FUNCTION__, path);
		ReleaseUserDeviceFile(handle);
		return -1;
	}
	return handle;
}

Framework::CStream* CIoman::OpenInternal(uint32 flags, const char* path)
{
	auto pathInfo = SplitPath(path);
	auto deviceIterator = m_devices.find(pathInfo.deviceName);
	if(deviceIterator == m_devices.end())
	{
		throw std::runtime_error("Device not found.");
	}
	auto stream = deviceIterator->second->GetFile(flags, pathInfo.devicePath.c_str());
	if(!stream)
	{
		throw std::runtime_error("File not found.");
	}
	return stream;
}

uint32 CIoman::Close(uint32 handle)
{
	CLog::GetInstance().Print(LOG_NAME, "Close(handle = %d);\r\n", handle);

	uint32 result = 0xFFFFFFFF;
	assert(!IsUserDeviceFileHandle(handle));
	try
	{
		auto file(m_files.find(handle));
		if(file == std::end(m_files))
		{
			throw std::runtime_error("Invalid file handle.");
		}
		FreeFileHandle(handle);
		//Returns handle instead of 0 (needed by Naruto: Ultimate Ninja 2)
		result = handle;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to close file : %s\r\n", __FUNCTION__, except.what());
	}
	return result;
}

uint32 CIoman::Read(uint32 handle, uint32 size, void* buffer)
{
	CLog::GetInstance().Print(LOG_NAME, "Read(handle = %d, size = 0x%X, buffer = ptr);\r\n", handle, size);

	uint32 result = 0xFFFFFFFF;
	assert(!IsUserDeviceFileHandle(handle));
	try
	{
		auto stream = GetFileStream(handle);
		if(stream->IsEOF())
		{
			result = 0;
		}
		else
		{
			result = static_cast<uint32>(stream->Read(buffer, size));
		}
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to read file : %s\r\n", __FUNCTION__, except.what());
	}
	return result;
}

uint32 CIoman::Write(uint32 handle, uint32 size, const void* buffer)
{
	CLog::GetInstance().Print(LOG_NAME, "Write(handle = %d, size = 0x%X, buffer = ptr);\r\n", handle, size);

	uint32 result = 0xFFFFFFFF;
	assert(!IsUserDeviceFileHandle(handle));
	try
	{
		auto stream = GetFileStream(handle);
		if(!stream)
		{
			throw std::runtime_error("Failed to obtain file stream.");
		}
		result = static_cast<uint32>(stream->Write(buffer, size));
		if((handle == FID_STDOUT) || (handle == FID_STDERR))
		{
			//Force flusing stdout and stderr
			stream->Flush();
		}
	}
	catch(const std::exception& except)
	{
		if((handle != FID_STDOUT) && (handle != FID_STDERR))
		{
			CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to write file : %s\r\n", __FUNCTION__, except.what());
		}
	}
	return result;
}

uint32 CIoman::Seek(uint32 handle, int32 position, uint32 whence)
{
	CLog::GetInstance().Print(LOG_NAME, "Seek(handle = %d, position = %d, whence = %d);\r\n",
	                          handle, position, whence);

	uint32 result = -1U;
	assert(!IsUserDeviceFileHandle(handle));
	try
	{
		auto stream = GetFileStream(handle);
		auto direction = ConvertWhence(whence);
		stream->Seek(position, direction);
		result = static_cast<uint32>(stream->Tell());
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to seek file : %s\r\n", __FUNCTION__, except.what());
	}
	return result;
}

int32 CIoman::Mkdir(const char* path)
{
	CLog::GetInstance().Print(LOG_NAME, "Mkdir(path = '%s');\r\n", path);
	try
	{
		auto pathInfo = SplitPath(path);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Device not found.");
		}

		return deviceIterator->second->MakeDirectory(pathInfo.devicePath.c_str()) ? 0 : -ERROR_EEXIST;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to create directory : %s\r\n", __FUNCTION__, except.what());
		return -1;
	}
}

int32 CIoman::Remove(const char* path)
{
	CLog::GetInstance().Print(LOG_NAME, "Remove(path = '%s');\r\n", path);
	try
	{
		auto pathInfo = SplitPath(path);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Device not found.");
		}
		return deviceIterator->second->RemoveFile(pathInfo.devicePath.c_str()) ? 0 : -ERROR_ENOENT;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to remove file '%s' : %s\r\n", __FUNCTION__, path, except.what());
		return -1;
	}
}

int32 CIoman::Rmdir(const char* path)
{
	CLog::GetInstance().Print(LOG_NAME, "Rmdir(path = '%s');\r\n", path);
	try
	{
		auto pathInfo = SplitPath(path);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Device not found.");
		}
		return deviceIterator->second->RemoveEmptyDirectory(pathInfo.devicePath.c_str()) ? 0 : -ERROR_ENOENT;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to remove directory '%s' : %s\r\n", __FUNCTION__, path, except.what());
		return -1;
	}
}

int32 CIoman::Dopen(const char* path)
{
	CLog::GetInstance().Print(LOG_NAME, "Dopen(path = '%s');\r\n",
	                          path);
	int32 handle = -1;
	try
	{
		auto pathInfo = SplitPath(path);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Device not found.");
		}
		auto directory = deviceIterator->second->GetDirectory(pathInfo.devicePath.c_str());
		handle = m_nextFileHandle++;
		m_directories[handle] = std::move(directory);
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to open directory : %s\r\n", __FUNCTION__, except.what());
	}
	return handle;
}

int32 CIoman::Dclose(uint32 handle)
{
	CLog::GetInstance().Print(LOG_NAME, "Dclose(handle = %d);\r\n",
	                          handle);

	auto directoryIterator = m_directories.find(handle);
	if(directoryIterator == std::end(m_directories))
	{
		return -1;
	}

	m_directories.erase(directoryIterator);
	return 0;
}

int32 CIoman::Dread(uint32 handle, Ioman::DIRENTRY* dirEntry)
{
	CLog::GetInstance().Print(LOG_NAME, "Dread(handle = %d, entry = ptr);\r\n",
	                          handle);

	auto directoryIterator = m_directories.find(handle);
	if(directoryIterator == std::end(m_directories))
	{
		return -1;
	}

	auto& directory = directoryIterator->second;
	if(directory->IsDone())
	{
		return 0;
	}

	directory->ReadEntry(dirEntry);

	return strlen(dirEntry->name);
}

uint32 CIoman::GetStat(const char* path, Ioman::STAT* stat)
{
	CLog::GetInstance().Print(LOG_NAME, "GetStat(path = '%s', stat = ptr);\r\n", path);

	try
	{
		//Try with device's built-in GetStat
		auto pathInfo = SplitPath(path);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator != m_devices.end())
		{
			bool succeeded = false;
			if(deviceIterator->second->TryGetStat(pathInfo.devicePath.c_str(), succeeded, *stat))
			{
				return succeeded ? 0 : -1;
			}
		}
	}
	catch(const std::exception& except)
	{
		//Warn, but carry on even if failed this
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying device's GetStat for '%s'. : %s\r\n",
		                         __FUNCTION__, path, except.what());
	}

	//Try with a directory
	{
		int32 fd = Dopen(path);
		if(fd >= 0)
		{
			Dclose(fd);
			memset(stat, 0, sizeof(Ioman::STAT));
			stat->mode = Ioman::STAT_MODE_DIR;
			return 0;
		}
	}

	//Try with a file
	{
		int32 fd = Open(Ioman::CDevice::OPEN_FLAG_RDONLY, path);
		if(fd >= 0)
		{
			uint32 size = Seek(fd, 0, SEEK_DIR_END);
			Close(fd);
			memset(stat, 0, sizeof(Ioman::STAT));
			stat->mode = Ioman::STAT_MODE_FILE;
			stat->loSize = size;
			return 0;
		}
	}

	return -1;
}

int32 CIoman::ChStat(const char* path, Ioman::STAT* stat, uint32 statMask)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_CHSTAT "(path = '%s', stat = ptr, statMask = 0x%08X);\r\n",
	                          path, statMask);
	return GetStat(path, stat);
}

int32 CIoman::AddDrv(CMIPS& context)
{
	auto devicePtr = context.m_State.nGPR[CMIPS::A0].nV0;

	CLog::GetInstance().Print(LOG_NAME, FUNCTION_ADDDRV "(devicePtr = 0x%08X);\r\n",
	                          devicePtr);

	auto device = reinterpret_cast<const Ioman::DEVICE*>(m_ram + devicePtr);
	auto deviceName = device->namePtr ? reinterpret_cast<const char*>(m_ram + device->namePtr) : nullptr;
	CLog::GetInstance().Print(LOG_NAME, "Requested registration of device '%s'.\r\n", deviceName);
	if(!deviceName)
	{
		return -1;
	}

	//Some devices get told that registration succeeded, but they aren't used:
	//- The ones Play has itself, such as "host" (needed for proper FF10 PSF initialization)
	//  or "hdd", which is registered as "hdd0".
	//- "pfs", since Play mounts partitions itself (see Mount).
	static const std::set<std::string> silentDevices = {"cdrom_stm", "host", "pfs"};
	if(silentDevices.count(deviceName) || m_devices.count(deviceName) || m_devices.count(std::string(deviceName) + "0"))
	{
		return 0;
	}

	m_userDevices[deviceName] = devicePtr;
	auto ops = reinterpret_cast<const Ioman::DEVICEOPS*>(m_ram + device->opsPtr);
	if(ops->initPtr != 0)
	{
		context.m_State.nGPR[CMIPS::A0].nV0 = devicePtr;
		RunThunk(context, ops->initPtr, CIopBios::SYSCALL_IOMAN_FINISHADDDRV, devicePtr);
	}
	return 0;
}

uint32 CIoman::DelDrv(uint32 drvNamePtr)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_DELDRV "(drvNamePtr = %s);\r\n",
	                          PrintStringParameter(m_ram, drvNamePtr).c_str());
	if(drvNamePtr == 0) return -1;
	auto deviceName = reinterpret_cast<const char*>(m_ram + drvNamePtr);
	return (m_userDevices.erase(deviceName) != 0) ? 0 : -1;
}

//Consoles find a device by its name without the unit number that can follow, such as "mass0"
bool CIoman::FindUserDevice(const std::string& name, uint32& devicePtr, uint32& unit) const
{
	auto userDeviceIterator = m_userDevices.find(name);
	unit = 0;
	if(userDeviceIterator == std::end(m_userDevices))
	{
		auto unitPosition = name.find_last_not_of("0123456789") + 1;
		if((unitPosition == 0) || (unitPosition == name.size())) return false;
		userDeviceIterator = m_userDevices.find(name.substr(0, unitPosition));
		if(userDeviceIterator == std::end(m_userDevices)) return false;
		unit = static_cast<uint32>(strtoul(name.c_str() + unitPosition, nullptr, 10));
	}
	devicePtr = userDeviceIterator->second;
	return true;
}

int32 CIoman::Rename(const char* srcPath, const char* dstPath)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_RENAME "(srcPath = '%s', dstPath = '%s');\r\n",
	                          srcPath, dstPath);
	int32 result = -1;
	try
	{
		auto srcPathInfo = SplitPath(srcPath);
		auto dstPathInfo = SplitPath(dstPath);
		if(srcPathInfo.deviceName != dstPathInfo.deviceName)
		{
			throw std::runtime_error("Renaming files across devices not supported.");
		}
		auto deviceIterator = m_devices.find(srcPathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Device not found.");
		}
		deviceIterator->second->Rename(srcPathInfo.devicePath.c_str(), dstPathInfo.devicePath.c_str());
		result = 0;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to rename file '%s' to '%s' : %s\r\n",
		                         __FUNCTION__, srcPath, dstPath, except.what());
	}
	return result;
}

int32 CIoman::DevCtlVirtual(CMIPS& context)
{
	uint32 deviceNamePtr = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 commandId = context.m_State.nGPR[CMIPS::A1].nV0;
	uint32 inputPtr = context.m_State.nGPR[CMIPS::A2].nV0;
	uint32 inputSize = context.m_State.nGPR[CMIPS::A3].nV0;
	uint32 outputPtr = context.m_pMemoryMap->GetWord(context.m_State.nGPR[CMIPS::SP].nV0 + 0x10);
	uint32 outputSize = context.m_pMemoryMap->GetWord(context.m_State.nGPR[CMIPS::SP].nV0 + 0x14);

	CLog::GetInstance().Print(LOG_NAME, FUNCTION_DEVCTL "(deviceName = %s, cmd = 0x%08X, input = 0x%08X, inputSize = 0x%08X, output = 0x%08X, outputSize = 0x%08X);\r\n",
	                          PrintStringParameter(m_ram, deviceNamePtr).c_str(), commandId, inputPtr, inputSize, outputPtr, outputSize);

	auto deviceName = reinterpret_cast<const char*>(m_ram + deviceNamePtr);
	auto input = reinterpret_cast<const uint32*>(m_ram + inputPtr);
	auto output = reinterpret_cast<uint32*>(m_ram + outputPtr);

	return DevCtl(deviceName, commandId, input, inputSize, output, outputSize);
}

//Partitions are directories on the host: new ones are empty, as if formatted. What's in
//others is kept: it's not worth losing saves because a program misjudged a partition.
int32 CIoman::Format(const char* fsName, const char* devicePath)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_FORMAT "(fsName = '%s', devicePath = '%s');\r\n",
	                          fsName, devicePath);
	try
	{
		auto pathInfo = SplitPath(devicePath);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Device not found.");
		}
		//Throws if there's no such partition
		deviceIterator->second->Mount(pathInfo.devicePath.c_str());
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occurred while trying to format '%s' : %s\r\n", __FUNCTION__, devicePath, except.what());
		return -1;
	}
	return 0;
}

int32 CIoman::Mount(const char* fsName, const char* devicePath)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_MOUNT "(fsName = '%s', devicePath = '%s');\r\n",
	                          fsName, devicePath);

	auto pathInfo = SplitPath(devicePath);
	auto deviceIterator = m_devices.find(pathInfo.deviceName);
	if(deviceIterator == m_devices.end())
	{
		return -1;
	}

	auto device = deviceIterator->second;
	uint32 result = 0;
	try
	{
		auto mountedDeviceName = std::string(fsName);
		//Strip any colons we might have in the string
		mountedDeviceName.erase(std::remove(mountedDeviceName.begin(), mountedDeviceName.end(), ':'), mountedDeviceName.end());
		if(m_devices.count(mountedDeviceName) != 0)
		{
			CLog::GetInstance().Warn(LOG_NAME, "%s: '%s' is already in use.\r\n", __FUNCTION__, mountedDeviceName.c_str());
			return -ERROR_EBUSY;
		}

		auto mountedDevice = device->Mount(pathInfo.devicePath.c_str());
		m_devices[mountedDeviceName] = mountedDevice;
		m_mountedDevices[mountedDeviceName] = devicePath;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occurred while trying to mount : %s : %s\r\n", __FUNCTION__, devicePath, except.what());
		result = -1;
	}
	return result;
}

int32 CIoman::Umount(const char* deviceName)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_UMOUNT "(deviceName = '%s');\r\n", deviceName);

	auto mountedDeviceName = std::string(deviceName);
	//Strip any colons we might have in the string
	mountedDeviceName.erase(std::remove(mountedDeviceName.begin(), mountedDeviceName.end(), ':'), mountedDeviceName.end());

	auto deviceIterator = m_devices.find(mountedDeviceName);
	if(deviceIterator == std::end(m_devices))
	{
		//Device not found
		return -1;
	}

	//We maybe need to make sure we don't have outstanding fds?
	m_devices.erase(deviceIterator);

	{
		auto mountedDeviceIterator = m_mountedDevices.find(mountedDeviceName);
		assert(mountedDeviceIterator != std::end(m_mountedDevices));
		m_mountedDevices.erase(mountedDeviceIterator);
	}

	return 0;
}

uint64 CIoman::Seek64(uint32 handle, int64 position, uint32 whence)
{
	CLog::GetInstance().Print(LOG_NAME, FUNCTION_SEEK64 "(handle = %d, position = %ld, whence = %d);\r\n",
	                          handle, position, whence);

	uint64 result = -1ULL;
	assert(!IsUserDeviceFileHandle(handle));
	try
	{
		auto stream = GetFileStream(handle);
		auto direction = ConvertWhence(whence);
		stream->Seek(position, direction);
		result = stream->Tell();
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occured while trying to seek file : %s\r\n", __FUNCTION__, except.what());
	}
	return result;
}

int32 CIoman::DevCtl(const char* deviceName, uint32 command, const uint32* input, uint32 inputSize, uint32* output, uint32 outputSize)
{
	uint32 result = 0;
	switch(command)
	{
	case DEVCTL_CDVD_READCLOCK:
		assert(inputSize == 0);
		assert(outputSize == 8);
		CLog::GetInstance().Print(LOG_NAME, "CdReadClock();\r\n");
		break;
	case DEVCTL_CDVD_GETERROR:
		assert(outputSize == 4);
		CLog::GetInstance().Print(LOG_NAME, "CdGetError();\r\n");
		output[0] = 0; //No error
		break;
	case DEVCTL_CDVD_STATUS:
		//Used by Star Soldier
		assert(outputSize == 4);
		CLog::GetInstance().Print(LOG_NAME, "CdStatus();\r\n");
		output[0] = 10; //CDVD_STATUS_PAUSED
		break;
	case DEVCTL_CDVD_DISKREADY:
		assert(inputSize == 4);
		assert(outputSize == 4);
		CLog::GetInstance().Print(LOG_NAME, "CdDiskReady(%d);\r\n", input[0]);
		output[0] = 2; //Disk ready
		break;
	case DEVCTL_HDD_STATUS:
		CLog::GetInstance().Print(LOG_NAME, "HddStatus();\r\n");
		break;
	case DEVCTL_HDD_MAXSECTOR:
		CLog::GetInstance().Print(LOG_NAME, "HddMaxSector();\r\n");
		result = 0x400000; //Max num of sectors per partition
		break;
	case DEVCTL_HDD_TOTALSECTOR:
		CLog::GetInstance().Print(LOG_NAME, "HddTotalSector();\r\n");
		result = 0x400000; //Number of sectors
		break;
	case DEVCTL_HDD_FREESECTOR:
		assert(outputSize == 4);
		CLog::GetInstance().Print(LOG_NAME, "HddFreeSector();\r\n");
		output[0] = 0x400000; //Number of sectors
		break;
	case DEVCTL_PFS_ZONESIZE:
		CLog::GetInstance().Print(LOG_NAME, "PfsZoneSize();\r\n");
		result = 0x1000000;
		break;
	case DEVCTL_PFS_ZONEFREE:
		CLog::GetInstance().Print(LOG_NAME, "PfsZoneFree();\r\n");
		result = 0x10;
		break;
	default:
		CLog::GetInstance().Warn(LOG_NAME, "DevCtl -> Unknown(deviceName = '%s', cmd = 0x%08X);\r\n", deviceName, command);
		break;
	}
	return result;
}

int32 CIoman::PreOpen(uint32 flags, const char* path)
{
	{
		uint32 devicePtr = 0;
		uint32 unit = 0;
		if(FindUserDevicePath(path, devicePtr, unit))
		{
			int32 handle = AllocateUserDeviceFile(devicePtr, unit, flags);
			if(handle >= 0)
			{
				m_files[handle].path = path;
				m_files[handle].flags = flags;
			}
			return handle;
		}
	}

	int32 handle = AllocateFileHandle();
	try
	{
		auto& file = m_files[handle];
		file.path = path;
		file.flags = flags;

		auto pathInfo = SplitPath(path);
		auto deviceIterator = m_devices.find(pathInfo.deviceName);
		if(deviceIterator == m_devices.end())
		{
			throw std::runtime_error("Unknown device.");
		}
		file.stream = deviceIterator->second->GetFile(flags, pathInfo.devicePath.c_str());
		if(!file.stream)
		{
			throw FileNotFoundException();
		}
	}
	catch(const CIoman::FileNotFoundException& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occurred while trying to open not existing file : %s\r\n", __FUNCTION__, path);
		FreeFileHandle(handle);

		return -ERROR_ENOENT;
	}
	catch(const std::exception& except)
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s: Error occurred while trying to open file : %s : %s\r\n", __FUNCTION__, path, except.what());
		FreeFileHandle(handle);

		return -1;
	}
	return handle;
}

Framework::STREAM_SEEK_DIRECTION CIoman::ConvertWhence(uint32 whence)
{
	switch(whence)
	{
	default:
		assert(false);
		[[fallthrough]];
	case SEEK_DIR_SET:
		return Framework::STREAM_SEEK_SET;
	case SEEK_DIR_CUR:
		return Framework::STREAM_SEEK_CUR;
	case SEEK_DIR_END:
		return Framework::STREAM_SEEK_END;
	}
}

bool CIoman::IsUserDeviceFileHandle(int32 fileHandle) const
{
	auto fileIterator = m_files.find(fileHandle);
	if(fileIterator == std::end(m_files)) return false;
	return GetUserDeviceFileDescPtr(fileHandle) != 0;
}

uint32 CIoman::GetUserDeviceFileDescPtr(int32 fileHandle) const
{
	auto fileIterator = m_files.find(fileHandle);
	assert(fileIterator != std::end(m_files));
	const auto& file = fileIterator->second;
	assert(!((file.descPtr != 0) && file.stream));
	return file.descPtr;
}

CIoman::USERDEVICEFILE* CIoman::GetUserDeviceFile(int32 handle) const
{
	return reinterpret_cast<USERDEVICEFILE*>(m_ram + GetUserDeviceFileDescPtr(handle));
}

bool CIoman::IsExtendedUserDevice(int32 handle) const
{
	auto device = reinterpret_cast<const Ioman::DEVICE*>(m_ram + GetUserDeviceFile(handle)->file.devicePtr);
	return (device->type & Ioman::DEVICE_TYPE_EXTENDED_MASK) == Ioman::DEVICE_TYPE_EXTENDED;
}

bool CIoman::FindUserDevicePath(const char* path, uint32& devicePtr, uint32& unit) const
{
	auto separator = strchr(path, ':');
	if(!separator) return false;
	auto deviceName = std::string(path, separator);
	//Play's own devices go first
	return (m_devices.count(deviceName) == 0) && FindUserDevice(deviceName, devicePtr, unit);
}

bool CIoman::IsUserDevicePath(const char* path) const
{
	uint32 devicePtr = 0;
	uint32 unit = 0;
	return FindUserDevicePath(path, devicePtr, unit);
}

//Calls a device's function for a file it has open, or that's only made for the call: it goes
//away with the call if finishSyscall is the one for closing or for 'getstat'
int32 CIoman::InvokeUserDevice(CMIPS& context, int32 handle, size_t opOffset, uint32 finishSyscall, uint32 arg1, uint32 arg2, uint32 arg3)
{
	auto userFile = GetUserDeviceFile(handle);
	auto device = reinterpret_cast<const Ioman::DEVICE*>(m_ram + userFile->file.devicePtr);
	bool isExtendedOp = (opOffset >= offsetof(Ioman::DEVICEOPS, renamePtr));
	uint32 methodPtr = 0;
	if(!isExtendedOp || IsExtendedUserDevice(handle))
	{
		methodPtr = *reinterpret_cast<const uint32*>(m_ram + device->opsPtr + opOffset);
	}
	if(methodPtr == 0)
	{
		if(finishSyscall != CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICEDREAD)
		{
			ReleaseUserDeviceFile(handle);
		}
		return -ERROR_EUNSUP;
	}
	context.m_State.nGPR[CMIPS::A0].nV0 = GetUserDeviceFileDescPtr(handle);
	context.m_State.nGPR[CMIPS::A1].nV0 = arg1;
	context.m_State.nGPR[CMIPS::A2].nV0 = arg2;
	context.m_State.nGPR[CMIPS::A3].nV0 = arg3;
	RunThunk(context, methodPtr, finishSyscall, handle);
	return 0;
}

//For functions that only have a path (in A0), on a device added by a module
int32 CIoman::InvokeUserDeviceWithPath(CMIPS& context, size_t opOffset, uint32 arg2, uint32 arg3)
{
	uint32 pathPtr = context.m_State.nGPR[CMIPS::A0].nV0;
	auto path = reinterpret_cast<const char*>(m_ram + pathPtr);
	uint32 devicePtr = 0;
	uint32 unit = 0;
	FRAMEWORK_MAYBE_UNUSED bool found = FindUserDevicePath(path, devicePtr, unit);
	assert(found);
	CLog::GetInstance().Print(LOG_NAME, "Calling function %d of the device of '%s'.\r\n", static_cast<int>(opOffset / 4), path);
	int32 handle = AllocateUserDeviceFile(devicePtr, unit, 0);
	if(handle < 0) return handle;
	uint32 devicePathPtr = pathPtr + static_cast<uint32>(strchr(path, ':') - path) + 1;
	return InvokeUserDevice(context, handle, opOffset, CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICECLOSE, devicePathPtr, arg2, arg3);
}

int32 CIoman::OpenVirtual(CMIPS& context, uint32 mode)
{
	uint32 pathPtr = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 flags = context.m_State.nGPR[CMIPS::A1].nV0;

	auto path = reinterpret_cast<const char*>(m_ram + pathPtr);

	CLog::GetInstance().Print(LOG_NAME, "OpenVirtual(flags = 0x%08X, path = '%s');\r\n", flags, path);

	int32 handle = PreOpen(flags, path);
	if(handle < 0)
	{
		//PreOpen failed, bail
		return handle;
	}

	if(IsUserDeviceFileHandle(handle))
	{
		uint32 devicePathPtr = pathPtr + static_cast<uint32>(strchr(path, ':') - path) + 1;
		return InvokeUserDevice(context, handle, offsetof(Ioman::DEVICEOPS, openPtr),
		                        CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICEOPEN, devicePathPtr, flags, mode);
	}

	return handle;
}

int32 CIoman::CloseVirtual(CMIPS& context)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;

	CLog::GetInstance().Print(LOG_NAME, "CloseVirtual(handle = %d);\r\n", handle);

	//IOMANX closes both with the same function
	if(m_directories.count(handle) != 0)
	{
		return Dclose(handle);
	}

	auto fileIterator = m_files.find(handle);
	if(fileIterator == std::end(m_files))
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s : Provided invalid fd %d.\r\n",
		                         __FUNCTION__, handle);
		return -1;
	}

	if(IsUserDeviceFileHandle(handle))
	{
		//The handle goes away once the device's function returns
		bool isDirectory = (GetUserDeviceFile(handle)->file.mode == Ioman::DEVICEFILE_MODE_DIR);
		return InvokeUserDevice(context, handle,
		                        isDirectory ? offsetof(Ioman::DEVICEOPS, dclosePtr) : offsetof(Ioman::DEVICEOPS, closePtr),
		                        CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICECLOSE);
	}
	else
	{
		return Close(handle);
	}
}

int32 CIoman::ReadVirtual(CMIPS& context)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 bufferPtr = context.m_State.nGPR[CMIPS::A1].nV0;
	uint32 count = context.m_State.nGPR[CMIPS::A2].nV0;

	CLog::GetInstance().Print(LOG_NAME, "ReadVirtual(handle = %d, size = 0x%X, buffer = ptr);\r\n", handle, count);

	auto fileIterator = m_files.find(handle);
	if(fileIterator == std::end(m_files))
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s : Provided invalid fd %d.\r\n",
		                         __FUNCTION__, handle);
		return -1;
	}

	if(IsUserDeviceFileHandle(handle))
	{
		uint32 descPtr = GetUserDeviceFileDescPtr(handle);
		auto desc = reinterpret_cast<Ioman::DEVICEFILE*>(m_ram + descPtr);
		return InvokeUserDeviceMethod(context, desc->devicePtr,
		                              offsetof(Ioman::DEVICEOPS, readPtr),
		                              descPtr, bufferPtr, count);
	}
	else
	{
		return Read(handle, count, m_ram + bufferPtr);
	}
}

int32 CIoman::WriteVirtual(CMIPS& context)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 bufferPtr = context.m_State.nGPR[CMIPS::A1].nV0;
	uint32 count = context.m_State.nGPR[CMIPS::A2].nV0;

	CLog::GetInstance().Print(LOG_NAME, "WriteVirtual(handle = %d, size = 0x%X, buffer = ptr);\r\n", handle, count);

	auto fileIterator = m_files.find(handle);
	if(fileIterator == std::end(m_files))
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s : Provided invalid fd %d.\r\n",
		                         __FUNCTION__, handle);
		return -1;
	}

	if(IsUserDeviceFileHandle(handle))
	{
		uint32 descPtr = GetUserDeviceFileDescPtr(handle);
		auto desc = reinterpret_cast<Ioman::DEVICEFILE*>(m_ram + descPtr);
		return InvokeUserDeviceMethod(context, desc->devicePtr,
		                              offsetof(Ioman::DEVICEOPS, writePtr),
		                              descPtr, bufferPtr, count);
	}
	else
	{
		return Write(handle, count, m_ram + bufferPtr);
	}
}

int32 CIoman::SeekVirtual(CMIPS& context)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 position = context.m_State.nGPR[CMIPS::A1].nV0;
	uint32 whence = context.m_State.nGPR[CMIPS::A2].nV0;

	CLog::GetInstance().Print(LOG_NAME, "SeekVirtual(handle = %d, position = %d, whence = %d);\r\n",
	                          handle, position, whence);

	auto fileIterator = m_files.find(handle);
	if(fileIterator == std::end(m_files))
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s : Provided invalid fd %d.\r\n",
		                         __FUNCTION__, handle);
		return -1;
	}

	if(IsUserDeviceFileHandle(handle))
	{
		uint32 descPtr = GetUserDeviceFileDescPtr(handle);
		auto desc = reinterpret_cast<Ioman::DEVICEFILE*>(m_ram + descPtr);
		return InvokeUserDeviceMethod(context, desc->devicePtr,
		                              offsetof(Ioman::DEVICEOPS, lseekPtr),
		                              descPtr, position, whence);
	}
	else
	{
		return Seek(handle, position, whence);
	}
}

int32 CIoman::IoctlVirtual(CMIPS& context)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 command = context.m_State.nGPR[CMIPS::A1].nV0;
	uint32 dataPtr = context.m_State.nGPR[CMIPS::A2].nV0;

	CLog::GetInstance().Print(LOG_NAME, "IoctlVirtual(handle = %d, command = 0x%08X, dataPtr = 0x%08X);\r\n",
	                          handle, command, dataPtr);

	if(!IsUserDeviceFileHandle(handle))
	{
		CLog::GetInstance().Warn(LOG_NAME, "%s : Command 0x%08X isn't supported on fd %d.\r\n", __FUNCTION__, command, handle);
		return -1;
	}

	return InvokeUserDeviceMethod(context, GetUserDeviceFile(handle)->file.devicePtr,
	                              offsetof(Ioman::DEVICEOPS, ioctlPtr),
	                              GetUserDeviceFileDescPtr(handle), command, dataPtr);
}

int32 CIoman::RemoveVirtual(CMIPS& context)
{
	auto path = reinterpret_cast<const char*>(m_ram + context.m_State.nGPR[CMIPS::A0].nV0);
	if(!IsUserDevicePath(path)) return Remove(path);
	return InvokeUserDeviceWithPath(context, offsetof(Ioman::DEVICEOPS, removePtr));
}

int32 CIoman::MkdirVirtual(CMIPS& context, uint32 mode)
{
	auto path = reinterpret_cast<const char*>(m_ram + context.m_State.nGPR[CMIPS::A0].nV0);
	if(!IsUserDevicePath(path)) return Mkdir(path);
	return InvokeUserDeviceWithPath(context, offsetof(Ioman::DEVICEOPS, mkdirPtr), mode);
}

int32 CIoman::RmdirVirtual(CMIPS& context)
{
	auto path = reinterpret_cast<const char*>(m_ram + context.m_State.nGPR[CMIPS::A0].nV0);
	if(!IsUserDevicePath(path)) return Rmdir(path);
	return InvokeUserDeviceWithPath(context, offsetof(Ioman::DEVICEOPS, rmdirPtr));
}

int32 CIoman::DopenVirtual(CMIPS& context)
{
	uint32 pathPtr = context.m_State.nGPR[CMIPS::A0].nV0;
	auto path = reinterpret_cast<const char*>(m_ram + pathPtr);
	if(!IsUserDevicePath(path)) return Dopen(path);

	CLog::GetInstance().Print(LOG_NAME, "DopenVirtual(path = '%s');\r\n", path);
	int32 handle = PreOpen(Ioman::DEVICEFILE_MODE_DIR, path);
	if(handle < 0) return handle;
	uint32 devicePathPtr = pathPtr + static_cast<uint32>(strchr(path, ':') - path) + 1;
	return InvokeUserDevice(context, handle, offsetof(Ioman::DEVICEOPS, dopenPtr),
	                        CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICEOPEN, devicePathPtr);
}

int32 CIoman::DcloseVirtual(CMIPS& context)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	return IsUserDeviceFileHandle(handle) ? CloseVirtual(context) : Dclose(handle);
}

int32 CIoman::DreadVirtual(CMIPS& context, bool extended)
{
	int32 handle = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 entryPtr = context.m_State.nGPR[CMIPS::A1].nV0;
	if(IsUserDeviceFileHandle(handle))
	{
		CLog::GetInstance().Print(LOG_NAME, "DreadVirtual(handle = %d, entry = ptr);\r\n", handle);
		auto userFile = GetUserDeviceFile(handle);
		if(userFile->file.mode != Ioman::DEVICEFILE_MODE_DIR) return -ERROR_EBADF;
		userFile->outputPtr = entryPtr;
		userFile->outputIsExtended = extended;
		memset(userFile->buffer, 0, sizeof(userFile->buffer));
		return InvokeUserDevice(context, handle, offsetof(Ioman::DEVICEOPS, dreadPtr),
		                        CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICEDREAD,
		                        GetUserDeviceFileDescPtr(handle) + offsetof(USERDEVICEFILE, buffer));
	}

	if(!extended)
	{
		return Dread(handle, reinterpret_cast<Ioman::DIRENTRY*>(m_ram + entryPtr));
	}
	Ioman::DIRENTRY entry = {};
	int32 result = Dread(handle, &entry);
	if(result > 0)
	{
		//Play's own files have the type where IOMAN and IOMANX look for it
		Ioman::DIRENTRYEX entryEx = {};
		static_cast<Ioman::STAT&>(entryEx.stat) = entry.stat;
		memcpy(entryEx.name, entry.name, sizeof(entryEx.name));
		memcpy(m_ram + entryPtr, &entryEx, sizeof(entryEx));
	}
	return result;
}

int32 CIoman::GetStatVirtual(CMIPS& context, bool extended)
{
	uint32 pathPtr = context.m_State.nGPR[CMIPS::A0].nV0;
	uint32 statPtr = context.m_State.nGPR[CMIPS::A1].nV0;
	auto path = reinterpret_cast<const char*>(m_ram + pathPtr);
	uint32 devicePtr = 0;
	uint32 unit = 0;
	if(FindUserDevicePath(path, devicePtr, unit))
	{
		CLog::GetInstance().Print(LOG_NAME, "GetStatVirtual(path = '%s', stat = ptr);\r\n", path);
		int32 handle = AllocateUserDeviceFile(devicePtr, unit, 0);
		if(handle < 0) return handle;
		auto userFile = GetUserDeviceFile(handle);
		userFile->outputPtr = statPtr;
		userFile->outputIsExtended = extended;
		uint32 devicePathPtr = pathPtr + static_cast<uint32>(strchr(path, ':') - path) + 1;
		return InvokeUserDevice(context, handle, offsetof(Ioman::DEVICEOPS, getstatPtr),
		                        CIopBios::SYSCALL_IOMAN_FINISHUSERDEVICEGETSTAT,
		                        devicePathPtr, GetUserDeviceFileDescPtr(handle) + offsetof(USERDEVICEFILE, buffer));
	}

	if(!extended)
	{
		return GetStat(path, reinterpret_cast<Ioman::STAT*>(m_ram + statPtr));
	}
	Ioman::STATEX stat = {};
	int32 result = GetStat(path, &stat);
	if(result >= 0)
	{
		memcpy(m_ram + statPtr, &stat, sizeof(stat));
	}
	return result;
}

int32 CIoman::ChStatVirtual(CMIPS& context, bool extended)
{
	auto path = reinterpret_cast<const char*>(m_ram + context.m_State.nGPR[CMIPS::A0].nV0);
	if(IsUserDevicePath(path))
	{
		return InvokeUserDeviceWithPath(context, offsetof(Ioman::DEVICEOPS, chstatPtr),
		                                context.m_State.nGPR[CMIPS::A1].nV0, context.m_State.nGPR[CMIPS::A2].nV0);
	}
	//Changes nothing on Play's own devices
	return GetStatVirtual(context, extended);
}

int32 CIoman::RenameVirtual(CMIPS& context)
{
	uint32 dstPathPtr = context.m_State.nGPR[CMIPS::A1].nV0;
	auto srcPath = reinterpret_cast<const char*>(m_ram + context.m_State.nGPR[CMIPS::A0].nV0);
	auto dstPath = reinterpret_cast<const char*>(m_ram + dstPathPtr);
	if(!IsUserDevicePath(srcPath)) return Rename(srcPath, dstPath);

	//The device's name can be left out
	auto separator = strchr(dstPath, ':');
	uint32 dstDevicePathPtr = separator ? (dstPathPtr + static_cast<uint32>(separator - dstPath) + 1) : dstPathPtr;
	return InvokeUserDeviceWithPath(context, offsetof(Ioman::DEVICEOPS, renamePtr), dstDevicePathPtr);
}

int32 CIoman::InvokeUserDeviceMethod(CMIPS& context, uint32 devicePtr, size_t opOffset, uint32 arg0, uint32 arg1, uint32 arg2)
{
	auto device = reinterpret_cast<Ioman::DEVICE*>(m_ram + devicePtr);
	auto opAddr = *reinterpret_cast<uint32*>(m_ram + device->opsPtr + opOffset);
	if(opAddr == 0)
	{
		CLog::GetInstance().Warn(LOG_NAME, "Device doesn't have function %d.\r\n", static_cast<int>(opOffset / 4));
		return -ERROR_EUNSUP;
	}
	context.m_State.nGPR[CMIPS::A0].nV0 = arg0;
	context.m_State.nGPR[CMIPS::A1].nV0 = arg1;
	context.m_State.nGPR[CMIPS::A2].nV0 = arg2;
	context.m_State.nPC = opAddr;
	return 0;
}

int32 CIoman::AllocateFileHandle()
{
	uint32 handle = m_nextFileHandle++;
	assert(m_files.find(handle) == std::end(m_files));
	m_files[handle] = FileInfo();
	return handle;
}

void CIoman::FreeFileHandle(uint32 handle)
{
	assert(m_files.find(handle) != std::end(m_files));
	m_files.erase(handle);
}

uint32 CIoman::GetFileMode(uint32 handle) const
{
	auto file(m_files.find(handle));
	if(file == std::end(m_files))
	{
		throw std::runtime_error("Invalid file handle.");
	}
	return file->second.flags;
}

Framework::CStream* CIoman::GetFileStream(uint32 handle)
{
	auto file(m_files.find(handle));
	if(file == std::end(m_files))
	{
		throw std::runtime_error("Invalid file handle.");
	}
	return file->second.stream;
}

void CIoman::SetFileStream(uint32 handle, Framework::CStream* stream)
{
	m_files.erase(handle);
	m_files[handle] = {stream};
}

//IOP Invoke
void CIoman::Invoke(CMIPS& context, unsigned int functionId)
{
	switch(functionId)
	{
	case 4:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(OpenVirtual(context));
		break;
	case 5:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(CloseVirtual(context));
		break;
	case 6:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(ReadVirtual(context));
		break;
	case 7:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(WriteVirtual(context));
		break;
	case 8:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(SeekVirtual(context));
		break;
	case 9:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(IoctlVirtual(context));
		break;
	case 10:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(RemoveVirtual(context));
		break;
	case 11:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(MkdirVirtual(context));
		break;
	case 12:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(RmdirVirtual(context));
		break;
	case 13:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(DopenVirtual(context));
		break;
	case 14:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(DcloseVirtual(context));
		break;
	case 15:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(DreadVirtual(context));
		break;
	case 16:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(GetStatVirtual(context));
		break;
	case 17:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(ChStatVirtual(context));
		break;
	case 20:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(AddDrv(context));
		break;
	case 21:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(DelDrv(
		    context.m_State.nGPR[CMIPS::A0].nV0));
		break;
	case 25:
		context.m_State.nGPR[CMIPS::V0].nD0 = static_cast<int32>(RenameVirtual(context));
		break;
	case 31:
		context.m_State.nGPR[CMIPS::V0].nD0 = DevCtlVirtual(context);
		break;
	default:
		CLog::GetInstance().Warn(LOG_NAME, "%s(%08X): Unknown function (%d) called.\r\n", __FUNCTION__, context.m_State.nPC, functionId);
		break;
	}
}

void CIoman::SaveState(Framework::CZipArchiveWriter& archive) const
{
	SaveMountedDevicesState(archive);
	SaveFilesState(archive);
	SaveUserDevicesState(archive);
}

void CIoman::LoadState(Framework::CZipArchiveReader& archive)
{
	LoadMountedDevicesState(archive);
	LoadFilesState(archive);
	LoadUserDevicesState(archive);
	//The thunk belongs to the memory that was just replaced: make a new one
	//when needed
	m_thunkPtr = 0;
}

void CIoman::SaveFilesState(Framework::CZipArchiveWriter& archive) const
{
	auto fileStateFile = std::make_unique<CXmlStateFile>(STATE_FILES_FILENAME, STATE_FILES_FILESNODE);
	auto filesStateNode = fileStateFile->GetRoot();

	for(const auto& filePair : m_files)
	{
		if(filePair.first == FID_STDOUT) continue;
		if(filePair.first == FID_STDERR) continue;

		const auto& file = filePair.second;

		auto fileStateNode = std::make_unique<Framework::Xml::CNode>(STATE_FILES_FILENODE, true);
		fileStateNode->InsertAttribute(Framework::Xml::CreateAttributeIntValue(STATE_FILES_FILENODE_IDATTRIBUTE, filePair.first));
		fileStateNode->InsertAttribute(Framework::Xml::CreateAttributeIntValue(STATE_FILES_FILENODE_FLAGSATTRIBUTE, file.flags));
		fileStateNode->InsertAttribute(Framework::Xml::CreateAttributeIntValue(STATE_FILES_FILENODE_DESCPTRATTRIBUTE, file.descPtr));
		fileStateNode->InsertAttribute(Framework::Xml::CreateAttributeInt64Value(STATE_FILES_FILENODE_POSITIONATTRIBUTE, file.stream ? file.stream->Tell() : 0));
		fileStateNode->InsertAttribute(Framework::Xml::CreateAttributeStringValue(STATE_FILES_FILENODE_PATHATTRIBUTE, file.path.c_str()));
		filesStateNode->InsertNode(std::move(fileStateNode));
	}

	archive.InsertFile(std::move(fileStateFile));
}

void CIoman::SaveUserDevicesState(Framework::CZipArchiveWriter& archive) const
{
	auto deviceStateFile = std::make_unique<CXmlStateFile>(STATE_USERDEVICES_FILENAME, STATE_USERDEVICES_DEVICESNODE);
	auto devicesStateNode = deviceStateFile->GetRoot();

	for(const auto& devicePair : m_userDevices)
	{
		auto deviceStateNode = std::make_unique<Framework::Xml::CNode>(STATE_USERDEVICES_DEVICENODE, true);
		deviceStateNode->InsertAttribute(Framework::Xml::CreateAttributeStringValue(STATE_USERDEVICES_DEVICENODE_NAMEATTRIBUTE, devicePair.first.c_str()));
		deviceStateNode->InsertAttribute(Framework::Xml::CreateAttributeIntValue(STATE_USERDEVICES_DEVICENODE_DESCPTRATTRIBUTE, devicePair.second));
		devicesStateNode->InsertNode(std::move(deviceStateNode));
	}

	archive.InsertFile(std::move(deviceStateFile));
}

void CIoman::SaveMountedDevicesState(Framework::CZipArchiveWriter& archive) const
{
	auto deviceStateFile = std::make_unique<CXmlStateFile>(STATE_MOUNTEDDEVICES_FILENAME, STATE_MOUNTEDDEVICES_DEVICESNODE);
	auto devicesStateNode = deviceStateFile->GetRoot();

	for(const auto& devicePair : m_mountedDevices)
	{
		auto deviceStateNode = std::make_unique<Framework::Xml::CNode>(STATE_MOUNTEDDEVICES_DEVICENODE, true);
		deviceStateNode->InsertAttribute(Framework::Xml::CreateAttributeStringValue(STATE_MOUNTEDDEVICES_DEVICENODE_NAMEATTRIBUTE, devicePair.first.c_str()));
		deviceStateNode->InsertAttribute(Framework::Xml::CreateAttributeStringValue(STATE_MOUNTEDDEVICES_DEVICENODE_PATHATTRIBUTE, devicePair.second.c_str()));
		devicesStateNode->InsertNode(std::move(deviceStateNode));
	}

	archive.InsertFile(std::move(deviceStateFile));
}

void CIoman::LoadFilesState(Framework::CZipArchiveReader& archive)
{
	std::experimental::erase_if(m_files,
	                            [](const FileMapType::value_type& filePair) {
		                            return (filePair.first != FID_STDOUT) && (filePair.first != FID_STDERR);
	                            });

	auto fileStateFile = CXmlStateFile(*archive.BeginReadFile(STATE_FILES_FILENAME));
	auto fileStateNode = fileStateFile.GetRoot();

	int32 maxFileId = FID_STDERR;
	auto fileNodes = fileStateNode->SelectNodes(STATE_FILES_FILESNODE "/" STATE_FILES_FILENODE);
	for(auto fileNode : fileNodes)
	{
		int32 id = 0, flags = 0, descPtr = 0;
		int64 position = 0;
		std::string path;
		if(!Framework::Xml::GetAttributeIntValue(fileNode, STATE_FILES_FILENODE_IDATTRIBUTE, &id)) break;
		if(!Framework::Xml::GetAttributeStringValue(fileNode, STATE_FILES_FILENODE_PATHATTRIBUTE, &path)) break;
		if(!Framework::Xml::GetAttributeIntValue(fileNode, STATE_FILES_FILENODE_FLAGSATTRIBUTE, &flags)) break;
		if(!Framework::Xml::GetAttributeIntValue(fileNode, STATE_FILES_FILENODE_DESCPTRATTRIBUTE, &descPtr)) break;
		if(!Framework::Xml::GetAttributeInt64Value(fileNode, STATE_FILES_FILENODE_POSITIONATTRIBUTE, &position)) break;

		FileInfo fileInfo;
		fileInfo.flags = flags;
		fileInfo.path = path;
		fileInfo.descPtr = descPtr;
		if(descPtr == 0)
		{
			fileInfo.stream = OpenInternal(flags, path.c_str());
			fileInfo.stream->Seek(position, Framework::STREAM_SEEK_SET);
		}
		m_files[id] = std::move(fileInfo);

		maxFileId = std::max(maxFileId, id);
	}
	m_nextFileHandle = maxFileId + 1;
}

void CIoman::LoadUserDevicesState(Framework::CZipArchiveReader& archive)
{
	m_userDevices.clear();

	auto deviceStateFile = CXmlStateFile(*archive.BeginReadFile(STATE_USERDEVICES_FILENAME));
	auto deviceStateNode = deviceStateFile.GetRoot();

	auto deviceNodes = deviceStateNode->SelectNodes(STATE_USERDEVICES_DEVICESNODE "/" STATE_USERDEVICES_DEVICENODE);
	for(auto deviceNode : deviceNodes)
	{
		std::string name;
		int32 descPtr = 0;
		if(!Framework::Xml::GetAttributeStringValue(deviceNode, STATE_USERDEVICES_DEVICENODE_NAMEATTRIBUTE, &name)) break;
		if(!Framework::Xml::GetAttributeIntValue(deviceNode, STATE_USERDEVICES_DEVICENODE_DESCPTRATTRIBUTE, &descPtr)) break;

		m_userDevices[name] = descPtr;
	}
}

void CIoman::LoadMountedDevicesState(Framework::CZipArchiveReader& archive)
{
	std::experimental::erase_if(m_devices,
	                            [this](const auto& devicePair) {
		                            return (m_mountedDevices.find(devicePair.first) != std::end(m_mountedDevices));
	                            });
	m_mountedDevices.clear();

	auto deviceStateFile = CXmlStateFile(*archive.BeginReadFile(STATE_MOUNTEDDEVICES_FILENAME));
	auto deviceStateNode = deviceStateFile.GetRoot();

	auto deviceNodes = deviceStateNode->SelectNodes(STATE_MOUNTEDDEVICES_DEVICESNODE "/" STATE_MOUNTEDDEVICES_DEVICENODE);
	for(auto deviceNode : deviceNodes)
	{
		std::string name;
		std::string path;
		if(!Framework::Xml::GetAttributeStringValue(deviceNode, STATE_MOUNTEDDEVICES_DEVICENODE_NAMEATTRIBUTE, &name)) break;
		if(!Framework::Xml::GetAttributeStringValue(deviceNode, STATE_MOUNTEDDEVICES_DEVICENODE_PATHATTRIBUTE, &path)) break;

		Mount(name.c_str(), path.c_str());
	}
}
