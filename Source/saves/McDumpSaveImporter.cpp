#include "McDumpSaveImporter.h"
#include <stdexcept>
#include "PtrStream.h"

void CMcDumpSaveImporter::Import(Framework::CStream& input, const fs::path& basePath)
{
	CMcDumpReader reader(input);
	m_importedDirectories.clear();
	m_sizeLeft = reader.GetCardSize();
	auto dir = reader.ReadRootDirectory();
	ImportDirectory(reader, dir, basePath);
}

void CMcDumpSaveImporter::ImportDirectory(CMcDumpReader& reader, const CMcDumpReader::Directory& dir, const fs::path& basePath)
{
	fs::create_directories(basePath);

	for(const auto& dirEntry : dir)
	{
		if(!(dirEntry.mode & CMcDumpReader::DF_EXISTS)) continue;
		if(IsSelfOrParent(dirEntry.name)) continue;
		auto entryOutputPath = basePath / GetHostName(dirEntry.name, sizeof(dirEntry.name));
		if(dirEntry.mode & CMcDumpReader::DF_DIRECTORY)
		{
			if(!m_importedDirectories.insert(dirEntry.cluster).second)
			{
				throw std::runtime_error("The file is damaged: a directory is in two places.");
			}
			auto subDir = reader.ReadDirectory(dirEntry.cluster, dirEntry.length);
			ImportDirectory(reader, subDir, entryOutputPath);
		}
		else
		{
			if(dirEntry.length > m_sizeLeft)
			{
				throw std::runtime_error("The file is damaged: there is more in it than the card holds.");
			}
			m_sizeLeft -= dirEntry.length;
			auto fileContents = reader.ReadFile(dirEntry.cluster, dirEntry.length);
			Framework::CPtrStream fileStream(fileContents.data(), fileContents.size());
			ExtractFile(fileStream, entryOutputPath, dirEntry.length);
		}
	}
}
