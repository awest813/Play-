#include "GSH_VulkanPipelineDiskCache.h"
#include <cstring>
#include <fstream>
#include <iterator>
#include "core/Settings.h"
#include "string_format.h"
#include "Log.h"

using namespace GSH_Vulkan;

#define LOG_NAME ("gsh_vulkan_pipelinediskcache")

namespace
{
	//Every file: a header, then the payload it describes
	struct FILE_HEADER
	{
		char magic[4];
		uint32 version;
		uint64 payloadSize;
		uint64 payloadHash;
	};
	static_assert(sizeof(FILE_HEADER) == 24);

	constexpr char g_driverCacheMagic[4] = {'P', 'V', 'K', 'C'};
	constexpr char g_listMagic[4] = {'P', 'V', 'K', 'L'};
	constexpr uint32 g_fileVersion = 1;

	//A list holds at most this many keys of each kind: more is a damaged file
	constexpr uint32 g_maxListSize = 0x10000;

	uint64 HashBytes(const uint8* bytes, size_t size)
	{
		//FNV-1a: catches damaged files, not tampering
		uint64 hash = 0xCBF29CE484222325ULL;
		for(size_t i = 0; i < size; i++)
		{
			hash ^= bytes[i];
			hash *= 0x100000001B3ULL;
		}
		return hash;
	}

	//The payload of a file with this magic, or nothing
	std::vector<uint8> ReadFile(const fs::path& path, const char (&magic)[4])
	{
		std::ifstream input(path, std::ios::binary);
		if(!input) return {};
		std::vector<uint8> contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
		if(contents.size() < sizeof(FILE_HEADER)) return {};
		FILE_HEADER header = {};
		memcpy(&header, contents.data(), sizeof(FILE_HEADER));
		if(memcmp(header.magic, magic, sizeof(header.magic)) != 0) return {};
		if(header.version != g_fileVersion) return {};
		if(header.payloadSize != (contents.size() - sizeof(FILE_HEADER))) return {};
		const uint8* payload = contents.data() + sizeof(FILE_HEADER);
		if(HashBytes(payload, header.payloadSize) != header.payloadHash) return {};
		return std::vector<uint8>(payload, payload + header.payloadSize);
	}

	//Writes another file and renames it over the old one, so a crash
	//halfway leaves the old file
	void WriteFile(const fs::path& path, const char (&magic)[4], const std::vector<uint8>& payload)
	{
		FILE_HEADER header = {};
		memcpy(header.magic, magic, sizeof(header.magic));
		header.version = g_fileVersion;
		header.payloadSize = payload.size();
		header.payloadHash = HashBytes(payload.data(), payload.size());

		std::error_code error;
		fs::create_directories(path.parent_path(), error);
		auto writePath = path;
		writePath += ".new";
		{
			std::ofstream output(writePath, std::ios::binary | std::ios::trunc);
			output.write(reinterpret_cast<const char*>(&header), sizeof(header));
			output.write(reinterpret_cast<const char*>(payload.data()), payload.size());
			if(!output)
			{
				CLog::GetInstance().Warn(LOG_NAME, "Can't write '%s'.\r\n", writePath.string().c_str());
				return;
			}
		}
		fs::rename(writePath, path, error);
		if(error)
		{
			CLog::GetInstance().Warn(LOG_NAME, "Can't replace '%s'.\r\n", path.string().c_str());
			fs::remove(writePath, error);
		}
	}

	template <typename ValueType>
	void Append(std::vector<uint8>& bytes, ValueType value)
	{
		auto valueBytes = reinterpret_cast<const uint8*>(&value);
		bytes.insert(bytes.end(), valueBytes, valueBytes + sizeof(ValueType));
	}

	template <typename ValueType>
	bool Read(const std::vector<uint8>& bytes, size_t& offset, ValueType& value)
	{
		if((bytes.size() - offset) < sizeof(ValueType)) return false;
		memcpy(&value, bytes.data() + offset, sizeof(ValueType));
		offset += sizeof(ValueType);
		return true;
	}
}

CPipelineDiskCache::CPipelineDiskCache(const ContextPtr& context, uint32 capsVersion)
    : m_context(context)
    , m_capsVersion(capsVersion)
{
	m_context->instance->vkGetPhysicalDeviceProperties(m_context->physicalDevice, &m_deviceProperties);

	//The driver checks the data too, but some drivers have crashed on data
	//from other drivers: it's only used if it was saved for this device
	auto data = ReadFile(GetDriverCachePath(), g_driverCacheMagic);
	if(!data.empty())
	{
		VkPipelineCacheHeaderVersionOne header = {};
		bool matches = (data.size() >= sizeof(header));
		if(matches)
		{
			memcpy(&header, data.data(), sizeof(header));
			matches =
			    (header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE) &&
			    (header.vendorID == m_deviceProperties.vendorID) &&
			    (header.deviceID == m_deviceProperties.deviceID) &&
			    (memcmp(header.pipelineCacheUUID, m_deviceProperties.pipelineCacheUUID, VK_UUID_SIZE) == 0);
		}
		if(!matches)
		{
			CLog::GetInstance().Print(LOG_NAME, "The saved pipeline cache is from another device or driver: starting a new one.\r\n");
			data.clear();
		}
	}

	auto createInfo = Framework::Vulkan::PipelineCacheCreateInfo();
	createInfo.initialDataSize = data.size();
	createInfo.pInitialData = data.empty() ? nullptr : data.data();
	auto result = m_context->device.vkCreatePipelineCache(m_context->device, &createInfo, nullptr, &m_context->pipelineCache);
	if((result != VK_SUCCESS) && !data.empty())
	{
		//Rejected data: start empty
		createInfo.initialDataSize = 0;
		createInfo.pInitialData = nullptr;
		result = m_context->device.vkCreatePipelineCache(m_context->device, &createInfo, nullptr, &m_context->pipelineCache);
	}
	CHECKVULKANERROR(result);
}

CPipelineDiskCache::~CPipelineDiskCache()
{
	m_context->device.vkDestroyPipelineCache(m_context->device, m_context->pipelineCache, nullptr);
	m_context->pipelineCache = VK_NULL_HANDLE;
}

void CPipelineDiskCache::SaveDriverCache()
{
	size_t size = 0;
	auto result = m_context->device.vkGetPipelineCacheData(m_context->device, m_context->pipelineCache, &size, nullptr);
	if((result != VK_SUCCESS) || (size == 0)) return;
	std::vector<uint8> data(size);
	result = m_context->device.vkGetPipelineCacheData(m_context->device, m_context->pipelineCache, &size, data.data());
	if(result != VK_SUCCESS) return;
	data.resize(size);
	WriteFile(GetDriverCachePath(), g_driverCacheMagic, data);
}

CPipelineDiskCache::PIPELINE_LIST CPipelineDiskCache::LoadList(const std::string& gameId, const char* pathName) const
{
	PIPELINE_LIST list;
	auto payload = ReadFile(GetListPath(gameId, pathName), g_listMagic);
	size_t offset = 0;
	uint32 capsVersion = 0, drawCount = 0, scaledCount = 0;
	if(!Read(payload, offset, capsVersion) || (capsVersion != m_capsVersion)) return list;
	if(!Read(payload, offset, drawCount) || !Read(payload, offset, scaledCount)) return list;
	if((drawCount > g_maxListSize) || (scaledCount > g_maxListSize)) return list;
	if((payload.size() - offset) != (sizeof(uint64) * (drawCount + scaledCount))) return list;
	list.draw.resize(drawCount);
	list.scaled.resize(scaledCount);
	for(auto& caps : list.draw)
	{
		Read(payload, offset, caps);
	}
	for(auto& caps : list.scaled)
	{
		Read(payload, offset, caps);
	}
	return list;
}

void CPipelineDiskCache::SaveList(const std::string& gameId, const char* pathName, const PIPELINE_LIST& list) const
{
	std::vector<uint8> payload;
	uint32 drawCount = static_cast<uint32>(std::min<size_t>(list.draw.size(), g_maxListSize));
	uint32 scaledCount = static_cast<uint32>(std::min<size_t>(list.scaled.size(), g_maxListSize));
	Append(payload, m_capsVersion);
	Append(payload, drawCount);
	Append(payload, scaledCount);
	for(uint32 i = 0; i < drawCount; i++)
	{
		Append(payload, list.draw[i]);
	}
	for(uint32 i = 0; i < scaledCount; i++)
	{
		Append(payload, list.scaled[i]);
	}
	WriteFile(GetListPath(gameId, pathName), g_listMagic, payload);
}

fs::path CPipelineDiskCache::GetDirectory() const
{
	return Play::Settings::Get(Play::Settings::CACHE_DIRECTORY) / "vulkan";
}

fs::path CPipelineDiskCache::GetDriverCachePath() const
{
	//One per device: a machine with two GPUs keeps both
	return GetDirectory() / string_format("driver_%08x_%08x.bin", m_deviceProperties.vendorID, m_deviceProperties.deviceID);
}

fs::path CPipelineDiskCache::GetListPath(const std::string& gameId, const char* pathName) const
{
	auto extension = string_format(".%s.pipelines", pathName);
	return GetDirectory() / "games" / Play::Settings::GetGameFileName(gameId, extension.c_str());
}
