#include "StateManifest.h"
#include <sstream>
#include <toml.hpp>
#include "string_format.h"
#include "zip/ZipArchiveReader.h"
#include "zip/ZipArchiveWriter.h"
#include "zip/ZipFile.h"

#ifndef PLAY_VERSION
#define PLAY_VERSION "unknown"
#endif

using namespace StateManifest;

namespace
{
	class CTextStateFile : public Framework::CZipFile
	{
	public:
		CTextStateFile(const char* name, std::string text)
		    : CZipFile(name)
		    , m_text(std::move(text))
		{
		}

		void Write(Framework::CStream& stream) override
		{
			stream.Write(m_text.data(), m_text.size());
		}

	private:
		std::string m_text;
	};

	//Older states hold no more than this, and a manifest is a few hundred bytes.
	constexpr uint64 MAX_MANIFEST_SIZE = 64 * 1024;
}

const SectionVersions& StateManifest::GetCurrentSectionVersions()
{
	static const SectionVersions versions =
	    {
	        {SECTION_EE, 1},
	        {SECTION_IOP, 1},
	        {SECTION_GS, 1},
	        {SECTION_VM_TIMING, 1},
	    };
	return versions;
}

MANIFEST StateManifest::MakeCurrent(std::string gameId, std::string bios)
{
	MANIFEST manifest;
	manifest.formatVersion = FORMAT_VERSION;
	manifest.build = PLAY_VERSION;
	manifest.gameId = std::move(gameId);
	manifest.bios = std::move(bios);
	manifest.sections = GetCurrentSectionVersions();
	return manifest;
}

MANIFEST StateManifest::MakeV1()
{
	MANIFEST manifest;
	manifest.formatVersion = 1;
	for(const auto& [name, version] : GetCurrentSectionVersions())
	{
		manifest.sections[name] = 1;
	}
	return manifest;
}

std::string StateManifest::Serialize(const MANIFEST& manifest)
{
	toml::table sections;
	for(const auto& [name, version] : manifest.sections)
	{
		sections.insert(name, static_cast<int64_t>(version));
	}
	toml::table root;
	root.insert("format", static_cast<int64_t>(manifest.formatVersion));
	root.insert("build", manifest.build);
	root.insert("game", manifest.gameId);
	root.insert("bios", manifest.bios);
	root.insert("sections", std::move(sections));

	std::ostringstream output;
	output << "# Play! save state manifest\n";
	output << root << "\n";
	return output.str();
}

MANIFEST StateManifest::Parse(const std::string& text)
{
	auto result = toml::parse(text);
	if(!result)
	{
		throw CIncompatibleStateException(string_format("The state's manifest is damaged (%s).",
		                                                std::string(result.error().description()).c_str()));
	}
	const auto& root = result.table();

	auto format = root["format"].value<int64_t>();
	if(!format || *format < 1 || *format > 0xFFFFFFFF)
	{
		throw CIncompatibleStateException("The state's manifest has no valid format version.");
	}

	MANIFEST manifest;
	manifest.formatVersion = static_cast<uint32>(*format);
	manifest.build = root["build"].value_or(std::string());
	manifest.gameId = root["game"].value_or(std::string());
	manifest.bios = root["bios"].value_or(std::string(BIOS_HLE));
	if(manifest.bios.empty())
	{
		throw CIncompatibleStateException("The state's manifest names no BIOS.");
	}
	if(auto sections = root["sections"].as_table())
	{
		for(const auto& [key, node] : *sections)
		{
			auto version = node.value<int64_t>();
			if(!version || *version < 1 || *version > 0xFFFFFFFF)
			{
				throw CIncompatibleStateException(string_format("The state's manifest has no valid version for section '%s'.",
				                                                std::string(key.str()).c_str()));
			}
			manifest.sections[std::string(key.str())] = static_cast<uint32>(*version);
		}
	}
	return manifest;
}

void StateManifest::CheckCompatibility(const MANIFEST& manifest)
{
	auto madeBy = manifest.build.empty() ? std::string("an unknown version of Play!") : string_format("Play! %s", manifest.build.c_str());
	if(manifest.formatVersion > FORMAT_VERSION)
	{
		throw CIncompatibleStateException(
		    string_format("This state was saved by %s in a newer format (version %u). This build reads up to version %u. Update Play! to load it.",
		                  madeBy.c_str(), manifest.formatVersion, FORMAT_VERSION));
	}
	const auto& current = GetCurrentSectionVersions();
	for(const auto& [name, version] : manifest.sections)
	{
		auto currentIterator = current.find(name);
		if(currentIterator == current.end())
		{
			throw CIncompatibleStateException(
			    string_format("This state was saved by %s and holds data ('%s') that this build doesn't know. Update Play! to load it.",
			                  madeBy.c_str(), name.c_str()));
		}
		if(version > currentIterator->second)
		{
			throw CIncompatibleStateException(
			    string_format("This state was saved by %s with a newer '%s' layout (version %u; this build reads up to %u). Update Play! to load it.",
			                  madeBy.c_str(), name.c_str(), version, currentIterator->second));
		}
		if(version < currentIterator->second)
		{
			//No migrations exist yet: every section is still at version 1.
			throw CIncompatibleStateException(
			    string_format("This state was saved by %s with an old '%s' layout (version %u) that this build can no longer read.",
			                  madeBy.c_str(), name.c_str(), version));
		}
	}
	for(const auto& [name, version] : current)
	{
		if(manifest.sections.find(name) == manifest.sections.end())
		{
			throw CIncompatibleStateException(
			    string_format("This state was saved by %s and has no '%s' data.", madeBy.c_str(), name.c_str()));
		}
	}
}

void StateManifest::CheckBios(const MANIFEST& manifest, const std::string& runningBios)
{
	if(manifest.bios == runningBios) return;
	auto describe = [](const std::string& bios) {
		return (bios == BIOS_HLE) ? std::string("the built-in BIOS") : std::string("a console BIOS");
	};
	if(describe(manifest.bios) != describe(runningBios))
	{
		throw CIncompatibleStateException(
		    string_format("This state was saved with %s, and %s is running. Boot the game with %s to load it.",
		                  describe(manifest.bios).c_str(), describe(runningBios).c_str(), describe(manifest.bios).c_str()));
	}
	throw CIncompatibleStateException(
	    "This state was saved with another console BIOS dump than the one running. Boot the game with the dump that saved it to load it.");
}

void StateManifest::Write(Framework::CZipArchiveWriter& archive, const MANIFEST& manifest)
{
	archive.InsertFile(std::make_unique<CTextStateFile>(FILE_NAME, Serialize(manifest)));
}

MANIFEST StateManifest::Read(Framework::CZipArchiveReader& archive)
{
	auto header = archive.GetFileHeader(FILE_NAME);
	if(!header)
	{
		return MakeV1();
	}
	if(header->uncompressedSize > MAX_MANIFEST_SIZE)
	{
		throw CIncompatibleStateException("The state's manifest is damaged (too large).");
	}
	std::string text;
	{
		auto stream = archive.BeginReadFile(FILE_NAME);
		text.resize(header->uncompressedSize);
		if(!text.empty() && stream->Read(text.data(), text.size()) != text.size())
		{
			throw CIncompatibleStateException("The state's manifest is damaged (truncated).");
		}
	}
	return Parse(text);
}
