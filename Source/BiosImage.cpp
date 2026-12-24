#include "BiosImage.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include "string_format.h"
#include "StdStreamUtils.h"
#include "core/Settings.h"
#include "xxhash.h"

using namespace Play;

namespace
{
	//An entry of the ROM directory: each file of the image, in order. Files
	//start at offset 0 and are 16-byte aligned.
	struct ROMDIR_ENTRY
	{
		char name[10];
		uint16 extInfoSize;
		uint32 size;
	};
	static_assert(sizeof(ROMDIR_ENTRY) == 0x10, "ROMDIR entries are 16 bytes");

	//Where to look for the directory. It follows the reset code, which is small.
	constexpr size_t ROMDIR_SEARCH_LIMIT = 0x40000;

	std::vector<uint8> ReadFile(const fs::path& path)
	{
		auto stream = Framework::CreateInputStdStream(path.native());
		std::vector<uint8> data(stream.GetLength());
		if(!data.empty())
		{
			stream.Read(data.data(), data.size());
		}
		return data;
	}

	std::string GetRegionName(char code)
	{
		switch(code)
		{
		case 'J':
			return "Japan";
		case 'A':
			return "USA";
		case 'E':
			return "Europe";
		case 'H':
			return "Asia";
		case 'C':
			return "China";
		case 'R':
			return "Russia";
		default:
			return string_format("unknown region '%c'", code);
		}
	}

	std::string ToLower(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(tolower(c)); });
		return text;
	}

	bool MayBeDump(const fs::path& path)
	{
		auto extension = ToLower(path.extension().string());
		return (extension == ".bin") || (extension == ".rom") || (extension == ".rom0");
	}
}

std::string BIOS_INFO::GetDescription() const
{
	return string_format("%s %s%s (%s)", version.c_str(), region.c_str(), console ? "" : ", development unit", date.c_str());
}

std::string BIOS_INFO::GetHashString() const
{
	return string_format("%016llx", static_cast<unsigned long long>(hash));
}

CBiosImage CBiosImage::Load(const fs::path& path)
{
	std::error_code errorCode;
	if(!fs::is_regular_file(path, errorCode))
	{
		throw std::runtime_error(string_format("BIOS dump '%s' not found.", path.string().c_str()));
	}
	auto size = fs::file_size(path, errorCode);
	if(errorCode || (size != ROM0_SIZE))
	{
		throw std::runtime_error(string_format("'%s' is %llu bytes; a PS2 BIOS dump (ROM0) is exactly 4 MiB.",
		                                       path.filename().string().c_str(), static_cast<unsigned long long>(size)));
	}
	auto image = FromMemory(ReadFile(path), path);
	image.LoadCompanions();
	return image;
}

CBiosImage CBiosImage::FromMemory(std::vector<uint8> rom0, const fs::path& path)
{
	CBiosImage image;
	image.m_path = path;
	image.m_rom0 = std::move(rom0);
	image.Parse();
	return image;
}

void CBiosImage::Parse()
{
	auto name = m_path.empty() ? std::string("The BIOS image") : string_format("'%s'", m_path.filename().string().c_str());
	if(m_rom0.size() != ROM0_SIZE)
	{
		throw std::runtime_error(string_format("%s is %llu bytes; a PS2 BIOS dump (ROM0) is exactly 4 MiB.",
		                                       name.c_str(), static_cast<unsigned long long>(m_rom0.size())));
	}

	//The directory's first entry describes the reset code, the file at offset 0.
	const ROMDIR_ENTRY* directory = nullptr;
	size_t directoryEnd = 0;
	for(size_t offset = 0; offset + 2 * sizeof(ROMDIR_ENTRY) <= ROMDIR_SEARCH_LIMIT; offset += 0x10)
	{
		auto entry = reinterpret_cast<const ROMDIR_ENTRY*>(m_rom0.data() + offset);
		if(memcmp(entry[0].name, "RESET\0\0\0\0\0", 10) == 0 && memcmp(entry[1].name, "ROMDIR\0\0\0\0", 10) == 0)
		{
			directory = entry;
			directoryEnd = offset + entry[1].size;
			break;
		}
	}
	if(!directory)
	{
		throw std::runtime_error(string_format("%s has no ROM directory: it isn't a PS2 BIOS dump, or the dump is damaged.", name.c_str()));
	}

	const uint8* romVer = nullptr;
	uint32 romVerSize = 0;
	size_t fileOffset = 0;
	for(auto entry = directory; reinterpret_cast<const uint8*>(entry) + sizeof(ROMDIR_ENTRY) <= m_rom0.data() + std::min(directoryEnd, m_rom0.size()); entry++)
	{
		if(entry->name[0] == 0) break;
		if((fileOffset + entry->size) > m_rom0.size())
		{
			throw std::runtime_error(string_format("%s lists a file past the end of the image: the dump is damaged.", name.c_str()));
		}
		if(memcmp(entry->name, "ROMVER\0\0\0\0", 10) == 0)
		{
			romVer = m_rom0.data() + fileOffset;
			romVerSize = entry->size;
		}
		fileOffset += (entry->size + 0xF) & ~0xF;
	}

	//"0160EC20010704": version 01.60, region E, C(onsole) or D(evelopment), date.
	if(!romVer || romVerSize < 14)
	{
		throw std::runtime_error(string_format("%s has no ROMVER file: it isn't a PS2 BIOS dump, or the dump is damaged.", name.c_str()));
	}
	std::string text(reinterpret_cast<const char*>(romVer), 14);
	bool digitsValid = std::all_of(text.begin(), text.begin() + 4, ::isdigit) && std::all_of(text.begin() + 6, text.end(), ::isdigit);
	if(!digitsValid || ((text[5] != 'C') && (text[5] != 'D')))
	{
		throw std::runtime_error(string_format("%s has an unreadable ROMVER ('%s'): the dump is damaged.", name.c_str(), text.c_str()));
	}

	int major = std::stoi(text.substr(0, 2));
	m_info.version = string_format("%d.%s", major, text.substr(2, 2).c_str());
	m_info.regionCode = text[4];
	m_info.region = GetRegionName(text[4]);
	m_info.console = (text[5] == 'C');
	m_info.date = text.substr(6, 4) + "-" + text.substr(10, 2) + "-" + text.substr(12, 2);
	m_info.hash = XXH3_64bits(m_rom0.data(), m_rom0.size());
}

void CBiosImage::LoadCompanions()
{
	auto load = [this](const char* extension, std::vector<uint8>& data) {
		//Case varies between dumping tools: try both.
		for(const auto& candidate : {std::string(extension), ToLower(extension)})
		{
			auto path = m_path;
			path.replace_extension(candidate);
			std::error_code errorCode;
			if(fs::is_regular_file(path, errorCode))
			{
				data = ReadFile(path);
				return;
			}
		}
	};
	load(".ROM1", m_rom1);
	load(".ROM2", m_rom2);
	load(".EROM", m_erom);
	load(".NVM", m_nvram);
	load(".MEC", m_mechaconVersion);
}

CBiosImage CBiosImage::LoadConfigured()
{
	auto imagePath = Settings::Get(Settings::BIOS_IMAGE_PATH);
	if(!imagePath.empty())
	{
		return Load(imagePath);
	}
	auto directory = Settings::Get(Settings::BIOS_DIRECTORY);
	auto entries = ScanDirectory(directory);
	for(const auto& entry : entries)
	{
		if(entry.valid) return Load(entry.path);
	}
	std::string message = string_format("The console BIOS mode needs a dump of your own console's BIOS in '%s'.", directory.string().c_str());
	if(!entries.empty())
	{
		message += string_format(" '%s' can't be used: %s", entries[0].path.filename().string().c_str(), entries[0].error.c_str());
	}
	throw std::runtime_error(message);
}

std::vector<CBiosImage::SCAN_ENTRY> CBiosImage::ScanDirectory(const fs::path& directory)
{
	std::vector<SCAN_ENTRY> entries;
	std::error_code errorCode;
	if(!fs::is_directory(directory, errorCode)) return entries;
	for(const auto& item : fs::directory_iterator(directory, errorCode))
	{
		if(!item.is_regular_file(errorCode) || !MayBeDump(item.path())) continue;
		SCAN_ENTRY entry;
		entry.path = item.path();
		try
		{
			auto image = Load(item.path());
			entry.valid = true;
			entry.info = image.GetInfo();
		}
		catch(const std::exception& exception)
		{
			entry.error = exception.what();
		}
		entries.push_back(std::move(entry));
	}
	std::sort(entries.begin(), entries.end(), [](const SCAN_ENTRY& a, const SCAN_ENTRY& b) { return a.path < b.path; });
	return entries;
}

const BIOS_INFO& CBiosImage::GetInfo() const
{
	return m_info;
}

const fs::path& CBiosImage::GetPath() const
{
	return m_path;
}

const std::vector<uint8>& CBiosImage::GetRom0() const
{
	return m_rom0;
}

const std::vector<uint8>& CBiosImage::GetRom1() const
{
	return m_rom1;
}

const std::vector<uint8>& CBiosImage::GetRom2() const
{
	return m_rom2;
}

const std::vector<uint8>& CBiosImage::GetErom() const
{
	return m_erom;
}

const std::vector<uint8>& CBiosImage::GetNvram() const
{
	return m_nvram;
}

const std::vector<uint8>& CBiosImage::GetMechaconVersion() const
{
	return m_mechaconVersion;
}
