#include "SaveImporterBase.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include "StdStreamUtils.h"
#include "iop/Iop_McServ.h"

void CSaveImporterBase::SetOverwritePromptHandler(const OverwritePromptHandlerType& overwritePromptHandler)
{
	m_overwritePromptHandler = overwritePromptHandler;
}

bool CSaveImporterBase::CanExtractFile(const fs::path& filePath)
{
	if(!fs::exists(filePath)) return true;
	if(m_overwriteAll) return true;
	if(!m_overwritePromptHandler) return true;

	auto result = m_overwritePromptHandler(fs::absolute(filePath).string());

	switch(result)
	{
	case OVERWRITE_YESTOALL:
		m_overwriteAll = true;
		[[fallthrough]];
	case OVERWRITE_YES:
		return true;
		break;
	case OVERWRITE_NO:
		return false;
		break;
	}

	return false;
}

void CSaveImporterBase::ExtractFile(Framework::CStream& input, const fs::path& outputPath, uint32 size)
{
	if(!CanExtractFile(outputPath))
	{
		Skip(input, size);
		return;
	}

	{
		auto output(Framework::CreateOutputStdStream(outputPath.native()));
		uint32 remaining = size;
		while(remaining != 0)
		{
			char buffer[0x1000];
			uint32 amount = std::min<uint32>(remaining, sizeof(buffer));
			ReadExactly(input, buffer, amount);
			output.Write(buffer, amount);
			remaining -= amount;
		}
	}

	//Closing the file may be what finds the disk full.
	if(fs::file_size(outputPath) != size)
	{
		throw std::runtime_error("Couldn't write a file of the save. The disk may be full.");
	}
}

void CSaveImporterBase::ReadExactly(Framework::CStream& input, void* buffer, size_t size)
{
	if(input.Read(buffer, size) != size)
	{
		throw std::runtime_error("The file is damaged: its end is missing.");
	}
}

void CSaveImporterBase::Skip(Framework::CStream& input, uint32 size)
{
	//Seeking could go past the end, which not every stream allows.
	while(size != 0)
	{
		char buffer[0x1000];
		uint32 amount = std::min<uint32>(size, sizeof(buffer));
		if(input.Read(buffer, amount) != amount) break;
		size -= amount;
	}
}

std::string CSaveImporterBase::GetHostName(const char* name, size_t maxLength)
{
	std::string result(name, strnlen(name, maxLength));
	if(result.empty() || (result == ".") || (result == "..") || (result.find('/') != std::string::npos))
	{
		throw std::runtime_error("The file is damaged: something in it has no valid name.");
	}
	return Iop::CMcServ::EncodeMcName(result);
}

bool CSaveImporterBase::IsSelfOrParent(const char* name)
{
	return !strcmp(name, ".") || !strcmp(name, "..");
}
