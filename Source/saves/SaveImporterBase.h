#pragma once

#include "filesystem_def.h"
#include <functional>
#include <string>
#include "Stream.h"

//The files that importers read come from anywhere: whatever is in them, an
//importer only writes inside the directory it's given, and throws
//(std::exception) if the file is damaged.
class CSaveImporterBase
{
public:
	enum OVERWRITE_PROMPT_RETURN
	{
		OVERWRITE_YES,
		OVERWRITE_YESTOALL,
		OVERWRITE_NO
	};

	typedef std::function<OVERWRITE_PROMPT_RETURN(const fs::path&)> OverwritePromptHandlerType;

	CSaveImporterBase() = default;
	virtual ~CSaveImporterBase() = default;

	virtual void Import(Framework::CStream&, const fs::path&) = 0;

	void SetOverwritePromptHandler(const OverwritePromptHandlerType&);

protected:
	bool CanExtractFile(const fs::path&);
	//Copies a file's contents to outputPath, or skips them if the player
	//wants to keep the file that's there. The input is after them either way.
	void ExtractFile(Framework::CStream& input, const fs::path& outputPath, uint32 size);

	//Throws if there isn't that much left.
	static void ReadExactly(Framework::CStream&, void*, size_t);
	//Stops at the end if there isn't that much left.
	static void Skip(Framework::CStream&, uint32);
	//Makes the host's name out of one in a memory card's directory, which
	//ends at a zero or at its maximum length. Throws if it isn't the name of
	//something in that directory.
	static std::string GetHostName(const char* name, size_t maxLength);
	static bool IsSelfOrParent(const char* name);

private:
	bool m_overwriteAll = false;
	OverwritePromptHandlerType m_overwritePromptHandler;
};
