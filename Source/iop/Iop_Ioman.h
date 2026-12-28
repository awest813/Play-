#pragma once

#include <map>
#include <memory>
#include "Iop_Module.h"
#include "Ioman_Defs.h"
#include "Ioman_Device.h"
#include "Stream.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipArchiveReader.h"

class CIopBios;

namespace Iop
{
	class CIoman : public CModule
	{
	public:
		enum
		{
			FID_STDOUT = 1,
			FID_STDERR = 2
		};

		enum
		{
			SEEK_DIR_SET = 0,
			SEEK_DIR_CUR = 1,
			SEEK_DIR_END = 2
		};

		class FileNotFoundException : public std::exception
		{
		};

		CIoman(CIopBios&, uint8*);
		virtual ~CIoman();

		std::string GetId() const override;
		std::string GetFunctionName(unsigned int) const override;
		void Invoke(CMIPS&, unsigned int) override;

		void SaveState(Framework::CZipArchiveWriter&) const override;
		void LoadState(Framework::CZipArchiveReader&) override;

		void RegisterDevice(const char*, const Ioman::DevicePtr&);

		uint32 Open(uint32, const char*);
		uint32 Close(uint32);
		uint32 Read(uint32, uint32, void*);
		uint32 Write(uint32, uint32, const void*);
		uint32 Seek(uint32, int32, uint32);
		int32 Mkdir(const char* path);
		int32 Dopen(const char*);
		int32 Dread(uint32, Ioman::DIRENTRY*);
		int32 Dclose(uint32);
		uint32 GetStat(const char*, Ioman::STAT*);
		int32 ChStat(const char*, Ioman::STAT*, uint32);
		uint32 DelDrv(uint32);
		int32 Rename(const char*, const char*);
		int32 Remove(const char*);
		int32 Rmdir(const char*);
		int32 Format(const char*, const char*);
		int32 Mount(const char*, const char*);
		int32 Umount(const char*);
		uint64 Seek64(uint32, int64, uint32);
		int32 DevCtl(const char*, uint32, const uint32*, uint32, uint32*, uint32);

		//These are to be called from VM code, because they might
		//execute user device code
		int32 OpenVirtual(CMIPS&, uint32 = 0644);
		int32 CloseVirtual(CMIPS&);
		int32 ReadVirtual(CMIPS&);
		int32 WriteVirtual(CMIPS&);
		int32 SeekVirtual(CMIPS&);
		int32 IoctlVirtual(CMIPS&);
		int32 RemoveVirtual(CMIPS&);
		int32 MkdirVirtual(CMIPS&, uint32 = 0755);
		int32 RmdirVirtual(CMIPS&);
		int32 DopenVirtual(CMIPS&);
		int32 DcloseVirtual(CMIPS&);
		//'extended' is for IOMANX's functions, which use STATEX and DIRENTRYEX
		int32 DreadVirtual(CMIPS&, bool extended = false);
		int32 GetStatVirtual(CMIPS&, bool extended = false);
		int32 ChStatVirtual(CMIPS&, bool extended = false);
		int32 RenameVirtual(CMIPS&);
		int32 AddDrv(CMIPS&);
		bool FindUserDevice(const std::string&, uint32&, uint32&) const;
		bool IsUserDevicePath(const char*) const;
		bool IsUserDeviceFileHandle(int32) const;
		int32 DevCtlVirtual(CMIPS&);

		//Called through BIOS syscalls by the thunk that runs a user device's
		//functions: they release what the call left behind, or give the program
		//what it returned. They return what the program gets as a result.
		int32 FinishUserDeviceOpen(int32 handle, int32 result);
		int32 FinishUserDeviceClose(int32 handle, int32 result);
		int32 FinishUserDeviceDread(int32 handle, int32 result);
		int32 FinishUserDeviceGetStat(int32 handle, int32 result);
		int32 FinishAddDrv(uint32 devicePtr, int32 result);

		uint32 GetFileMode(uint32) const;

		Framework::CStream* GetFileStream(uint32);
		void SetFileStream(uint32, Framework::CStream*);

	private:
		struct FileInfo
		{
			FileInfo() = default;

			FileInfo(Framework::CStream* stream)
			    : stream(stream)
			{
			}

			FileInfo(FileInfo&& rhs) noexcept
			{
				MoveFrom(std::move(rhs));
			}

			~FileInfo()
			{
				Reset();
			}

			FileInfo& operator=(FileInfo&& rhs) noexcept
			{
				MoveFrom(std::move(rhs));
				return (*this);
			}

			void MoveFrom(FileInfo&& rhs)
			{
				Reset();
				std::swap(stream, rhs.stream);
				std::swap(path, rhs.path);
				std::swap(flags, rhs.flags);
				std::swap(descPtr, rhs.descPtr);
			}

			void Reset()
			{
				delete stream;
				stream = nullptr;
				flags = 0;
				descPtr = 0;
				path.clear();
			}

			FileInfo& operator=(const FileInfo&) = delete;
			FileInfo(const FileInfo&) = delete;

			Framework::CStream* stream = nullptr;
			uint32 descPtr = 0;
			std::string path;
			uint32 flags = 0;
		};

		typedef std::map<int32, FileInfo> FileMapType;
		typedef std::map<uint32, Ioman::DirectoryIteratorPtr> DirectoryMapType;
		typedef std::map<std::string, Ioman::DevicePtr> DeviceMapType;
		typedef std::map<std::string, uint32> UserDeviceMapType;
		typedef std::map<std::string, std::string> MountedDeviceMapType;

		//What user devices get as a file, and what's needed to finish a call
		struct USERDEVICEFILE
		{
			enum
			{
				//Later versions of DIRENTRYEX are aligned to 64 bytes
				BUFFER_SIZE = 0x180,
			};

			Ioman::DEVICEFILE file;
			uint32 outputPtr;
			uint32 outputIsExtended;
			uint32 padding[10];
			uint8 buffer[BUFFER_SIZE];
		};
		static_assert(sizeof(USERDEVICEFILE) == 0x1C0);

		void PrepareThunk();
		bool FindUserDevicePath(const char*, uint32&, uint32&) const;
		int32 AllocateUserDeviceFile(uint32 devicePtr, uint32 unit, uint32 mode);
		void ReleaseUserDeviceFile(int32);
		int32 InvokeUserDevice(CMIPS&, int32 handle, size_t opOffset, uint32 finishSyscall, uint32 arg1 = 0, uint32 arg2 = 0, uint32 arg3 = 0);
		int32 InvokeUserDeviceWithPath(CMIPS&, size_t opOffset, uint32 arg2 = 0, uint32 arg3 = 0);
		void RunThunk(CMIPS&, uint32 methodPtr, uint32 finishSyscall, uint32 finishArg);
		bool IsExtendedUserDevice(int32 handle) const;
		USERDEVICEFILE* GetUserDeviceFile(int32 handle) const;
		Framework::CStream* OpenInternal(uint32, const char*);
		int32 AllocateFileHandle();
		void FreeFileHandle(uint32);
		int32 PreOpen(uint32, const char*);

		static Framework::STREAM_SEEK_DIRECTION ConvertWhence(uint32);

		int32 InvokeUserDeviceMethod(CMIPS&, uint32, size_t offset, uint32 arg0 = 0, uint32 arg1 = 0, uint32 arg2 = 0);

		uint32 GetUserDeviceFileDescPtr(int32) const;

		void SaveFilesState(Framework::CZipArchiveWriter&) const;
		void SaveUserDevicesState(Framework::CZipArchiveWriter&) const;
		void SaveMountedDevicesState(Framework::CZipArchiveWriter&) const;

		void LoadFilesState(Framework::CZipArchiveReader&);
		void LoadUserDevicesState(Framework::CZipArchiveReader&);
		void LoadMountedDevicesState(Framework::CZipArchiveReader&);

		FileMapType m_files;
		DirectoryMapType m_directories;
		DeviceMapType m_devices;
		UserDeviceMapType m_userDevices;
		MountedDeviceMapType m_mountedDevices;
		CIopBios& m_bios;
		uint8* m_ram;
		uint32 m_nextFileHandle;
		uint32 m_thunkPtr = 0;
	};

	typedef std::shared_ptr<CIoman> IomanPtr;
}
