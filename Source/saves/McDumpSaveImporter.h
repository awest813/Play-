#pragma once

#include <set>
#include "SaveImporterBase.h"
#include "McDumpReader.h"

class CMcDumpSaveImporter : public CSaveImporterBase
{
public:
	virtual ~CMcDumpSaveImporter() = default;

	void Import(Framework::CStream&, const fs::path&) override;

private:
	void ImportDirectory(CMcDumpReader&, const CMcDumpReader::Directory&, const fs::path&);

	//A damaged card can have directories inside themselves, or count the
	//same clusters many times.
	std::set<uint32> m_importedDirectories;
	uint64 m_sizeLeft = 0;
};
