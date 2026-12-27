#pragma once

#include <string>
#include "../Ioman_Device.h"

namespace Iop
{
	namespace Ioman
	{
		class CDirectoryDevice : public CDevice
		{
		public:
			virtual ~CDirectoryDevice() = default;

			Framework::CStream* GetFile(uint32, const char*) override;
			DirectoryIteratorPtr GetDirectory(const char*) override;
			bool MakeDirectory(const char*) override;
			void Rename(const char*, const char*) override;
			bool RemoveFile(const char*) override;
			bool RemoveEmptyDirectory(const char*) override;

		protected:
			virtual fs::path GetBasePath() = 0;

		private:
			fs::path GetHostPath(const char*);
		};
	}
}
