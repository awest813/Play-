#pragma once

#include <string>
#include <vector>
#include "filesystem_def.h"
#include "GSH_VulkanContext.h"

namespace GSH_Vulkan
{
	//Keeps compiled pipelines between runs, in the cache directory setting:
	//- the driver's pipeline cache (VkPipelineCache), so creating a pipeline
	//  it has seen before skips compiling its shaders;
	//- for each game, the draw pipelines it used, so they can be created
	//  when it starts instead of in the middle of a frame.
	//Files that are damaged, from another device or driver, or from another
	//version of the pipeline keys are ignored.
	class CPipelineDiskCache
	{
	public:
		//Keys of the draw pipelines a game used (CDraw::PipelineCapsInt)
		struct PIPELINE_LIST
		{
			std::vector<uint64> draw;
			//Those of the upscaled draw (CDrawScaled)
			std::vector<uint64> scaled;
		};

		//Creates the context's pipeline cache, from what was saved for this
		//device if anything was. capsVersion identifies the meaning of the
		//draw pipeline keys: lists saved with another one are ignored.
		CPipelineDiskCache(const ContextPtr&, uint32 capsVersion);
		//Destroys the context's pipeline cache, without saving it.
		~CPipelineDiskCache();

		CPipelineDiskCache(const CPipelineDiskCache&) = delete;
		CPipelineDiskCache& operator=(const CPipelineDiskCache&) = delete;

		void SaveDriverCache();

		//pathName tells the draw paths apart (their pipelines differ)
		PIPELINE_LIST LoadList(const std::string& gameId, const char* pathName) const;
		void SaveList(const std::string& gameId, const char* pathName, const PIPELINE_LIST&) const;

		//The files: exposed for tests
		fs::path GetDriverCachePath() const;
		fs::path GetListPath(const std::string& gameId, const char* pathName) const;

	private:
		fs::path GetDirectory() const;

		ContextPtr m_context;
		uint32 m_capsVersion = 0;
		VkPhysicalDeviceProperties m_deviceProperties = {};
	};
}
