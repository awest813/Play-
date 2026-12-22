//Runs the libretro core the way a frontend does, with Vulkan.

#include <dlfcn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#include "MemStream.h"
#include "PtrStream.h"
#include "zip/ZipArchiveReader.h"
#include "zip/ZipArchiveWriter.h"
#include "libretro.h"
#include "libretro_vulkan.h"

namespace fs = std::filesystem;

#define CHECK(condition)                                                            \
	do                                                                              \
	{                                                                               \
		if(!(condition))                                                            \
		{                                                                           \
			fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
			_exit(1);                                                               \
		}                                                                           \
	} while(0)

static const int RESULT_SKIPPED = 77;

struct CORE
{
	void* library = nullptr;
#define CORE_FUNCTION(name) decltype(&::name) name = nullptr
	CORE_FUNCTION(retro_set_environment);
	CORE_FUNCTION(retro_set_video_refresh);
	CORE_FUNCTION(retro_set_audio_sample);
	CORE_FUNCTION(retro_set_audio_sample_batch);
	CORE_FUNCTION(retro_set_input_poll);
	CORE_FUNCTION(retro_set_input_state);
	CORE_FUNCTION(retro_init);
	CORE_FUNCTION(retro_deinit);
	CORE_FUNCTION(retro_get_system_av_info);
	CORE_FUNCTION(retro_load_game);
	CORE_FUNCTION(retro_unload_game);
	CORE_FUNCTION(retro_run);
	CORE_FUNCTION(retro_reset);
	CORE_FUNCTION(retro_serialize_size);
	CORE_FUNCTION(retro_serialize);
	CORE_FUNCTION(retro_unserialize);
#undef CORE_FUNCTION

	explicit CORE(const char* path)
	{
		library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
		if(!library) fprintf(stderr, "%s\n", dlerror());
		CHECK(library);
#define LOAD(name)                                                  \
	name = reinterpret_cast<decltype(name)>(dlsym(library, #name)); \
	CHECK(name)
		LOAD(retro_set_environment);
		LOAD(retro_set_video_refresh);
		LOAD(retro_set_audio_sample);
		LOAD(retro_set_audio_sample_batch);
		LOAD(retro_set_input_poll);
		LOAD(retro_set_input_state);
		LOAD(retro_init);
		LOAD(retro_deinit);
		LOAD(retro_get_system_av_info);
		LOAD(retro_load_game);
		LOAD(retro_unload_game);
		LOAD(retro_run);
		LOAD(retro_reset);
		LOAD(retro_serialize_size);
		LOAD(retro_serialize);
		LOAD(retro_unserialize);
#undef LOAD
	}
};

struct PICTURE
{
	uint32_t width = 0;
	uint32_t height = 0;
	std::vector<uint8_t> pixels;

	const uint8_t* At(uint32_t x, uint32_t y) const
	{
		return pixels.data() + ((y * width) + x) * 4;
	}
};

//The frontend
static unsigned g_optionsVersion = 2;
static std::map<std::string, std::string> g_options;
static std::map<std::string, std::vector<std::string>> g_optionValues;
static bool g_optionsUpdated = false;
static retro_hw_render_callback g_hwRender = {};
static const retro_hw_render_context_negotiation_interface_vulkan* g_negotiation = nullptr;
static retro_hw_render_interface_vulkan g_interface = {};
static retro_game_geometry g_geometry = {};
static VkInstance g_instance = VK_NULL_HANDLE;
static retro_vulkan_context g_context = {};
static retro_vulkan_image g_image = {};
static std::mutex g_queueMutex;
//Frontends only take pictures from retro_run
static bool g_running = false;
static unsigned g_frameWidth = 0;
static unsigned g_frameHeight = 0;
static unsigned g_frameCount = 0;

static void AddOption(const std::string& key, const std::string& defaultValue, const std::vector<std::string>& values)
{
	CHECK(g_optionValues.count(key) == 0);
	bool hasDefault = false;
	for(const auto& value : values)
	{
		hasDefault |= (value == defaultValue);
	}
	CHECK(hasDefault);
	g_optionValues[key] = values;
	g_options.emplace(key, defaultValue);
}

static void SetOption(const char* key, const char* value)
{
	bool known = false;
	for(const auto& knownValue : g_optionValues.at(key))
	{
		known |= (knownValue == value);
	}
	CHECK(known);
	g_options[key] = value;
	g_optionsUpdated = true;
}

static bool Environment(unsigned command, void* data)
{
	switch(command)
	{
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*reinterpret_cast<unsigned*>(data) = g_optionsVersion;
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
	{
		auto options = reinterpret_cast<const retro_core_options_v2*>(data);
		CHECK(g_optionsVersion == 2);
		g_optionValues.clear();
		std::map<std::string, unsigned> categories;
		for(auto category = options->categories; category->key; category++)
		{
			categories[category->key] = 0;
		}
		for(auto definition = options->definitions; definition->key; definition++)
		{
			CHECK(definition->desc && definition->info);
			CHECK(categories.count(definition->category_key) != 0);
			categories[definition->category_key]++;
			std::vector<std::string> values;
			for(auto value = definition->values; value->value; value++)
			{
				values.push_back(value->value);
			}
			AddOption(definition->key, definition->default_value, values);
		}
		for(const auto& [category, count] : categories)
		{
			CHECK(count != 0);
		}
		return true;
	}
	case RETRO_ENVIRONMENT_SET_VARIABLES:
		CHECK(g_optionsVersion < 2);
		g_optionValues.clear();
		for(auto variable = reinterpret_cast<const retro_variable*>(data); variable->key; variable++)
		{
			std::string text = variable->value;
			auto separator = text.find("; ");
			CHECK(separator != std::string::npos);
			std::istringstream stream(text.substr(separator + 2));
			std::vector<std::string> values;
			for(std::string value; std::getline(stream, value, '|');)
			{
				values.push_back(value);
			}
			CHECK(!values.empty());
			AddOption(variable->key, values[0], values);
		}
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE:
	{
		auto variable = reinterpret_cast<retro_variable*>(data);
		auto option = g_options.find(variable->key);
		CHECK(option != g_options.end());
		variable->value = option->second.c_str();
		return true;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*reinterpret_cast<bool*>(data) = g_optionsUpdated;
		g_optionsUpdated = false;
		return true;
	case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
		*reinterpret_cast<unsigned*>(data) = RETRO_HW_CONTEXT_VULKAN;
		return true;
	case RETRO_ENVIRONMENT_SET_HW_RENDER:
		g_hwRender = *reinterpret_cast<const retro_hw_render_callback*>(data);
		return g_hwRender.context_type == RETRO_HW_CONTEXT_VULKAN;
	case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
		g_negotiation = reinterpret_cast<const retro_hw_render_context_negotiation_interface_vulkan*>(data);
		return true;
	case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
		*reinterpret_cast<const retro_hw_render_interface**>(data) = reinterpret_cast<const retro_hw_render_interface*>(&g_interface);
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
		CHECK(g_running);
		g_geometry = *reinterpret_cast<const retro_game_geometry*>(data);
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	default:
		return false;
	}
}

static void VideoRefresh(const void* data, unsigned width, unsigned height, size_t)
{
	CHECK(g_running);
	CHECK(data == RETRO_HW_FRAME_BUFFER_VALID);
	g_frameWidth = width;
	g_frameHeight = height;
	g_frameCount++;
}

//Returns whether there's a device to test with
static bool CreateInstance()
{
	VkInstanceCreateInfo createInfo = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
	createInfo.pApplicationInfo = g_negotiation->get_application_info();
	if(vkCreateInstance(&createInfo, nullptr, &g_instance) != VK_SUCCESS) return false;
	uint32_t count = 0;
	vkEnumeratePhysicalDevices(g_instance, &count, nullptr);
	return count != 0;
}

static void CreateContext()
{
	g_context = {};
	const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
	VkPhysicalDeviceFeatures features = {};
	CHECK(g_negotiation->create_device(&g_context, g_instance, VK_NULL_HANDLE, VK_NULL_HANDLE, &vkGetInstanceProcAddr, extensions, 1, nullptr, 0, &features));
	CHECK(g_context.gpu && g_context.device && g_context.queue && g_context.presentation_queue);

	g_interface = {};
	g_interface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
	g_interface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
	g_interface.instance = g_instance;
	g_interface.gpu = g_context.gpu;
	g_interface.device = g_context.device;
	g_interface.get_device_proc_addr = &vkGetDeviceProcAddr;
	g_interface.get_instance_proc_addr = &vkGetInstanceProcAddr;
	g_interface.queue = g_context.queue;
	g_interface.queue_index = g_context.queue_family_index;
	g_interface.set_image = [](void*, const retro_vulkan_image* image, uint32_t semaphoreCount, const VkSemaphore*, uint32_t) {
		CHECK(g_running);
		CHECK(semaphoreCount == 0);
		CHECK(image->image_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
		g_image = *image;
	};
	g_interface.get_sync_index = [](void*) -> uint32_t { return 0; };
	g_interface.get_sync_index_mask = [](void*) -> uint32_t { return 1; };
	g_interface.lock_queue = [](void*) { g_queueMutex.lock(); };
	g_interface.unlock_queue = [](void*) { g_queueMutex.unlock(); };
	g_interface.wait_sync_index = [](void*) {};
	g_hwRender.context_reset();
}

static void DestroyContext()
{
	g_hwRender.context_destroy();
	vkDeviceWaitIdle(g_context.device);
	vkDestroyDevice(g_context.device, nullptr);
	if(g_negotiation->destroy_device) g_negotiation->destroy_device();
	g_context = {};
	g_interface = {};
	g_image = {};
}

static void Run(const CORE& core, unsigned frames)
{
	for(unsigned i = 0; i < frames; i++)
	{
		g_running = true;
		core.retro_run();
		g_running = false;
	}
}

static uint32_t FindMemoryType(uint32_t typeBits)
{
	const VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	VkPhysicalDeviceMemoryProperties properties = {};
	vkGetPhysicalDeviceMemoryProperties(g_context.gpu, &properties);
	for(uint32_t i = 0; i < properties.memoryTypeCount; i++)
	{
		if((typeBits & (1 << i)) && ((properties.memoryTypes[i].propertyFlags & flags) == flags)) return i;
	}
	CHECK(!"no host visible memory");
	return 0;
}

//The picture the core gave last
static PICTURE ReadPicture()
{
	CHECK(g_image.image_view != VK_NULL_HANDLE);
	CHECK(g_image.create_info.format == VK_FORMAT_R8G8B8A8_UNORM);
	auto device = g_context.device;
	PICTURE result;
	result.width = g_frameWidth;
	result.height = g_frameHeight;
	result.pixels.resize(result.width * result.height * 4);

	VkBufferCreateInfo bufferInfo = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
	bufferInfo.size = result.pixels.size();
	bufferInfo.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	VkBuffer buffer = VK_NULL_HANDLE;
	CHECK(vkCreateBuffer(device, &bufferInfo, nullptr, &buffer) == VK_SUCCESS);
	VkMemoryRequirements requirements = {};
	vkGetBufferMemoryRequirements(device, buffer, &requirements);
	VkMemoryAllocateInfo memoryInfo = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
	memoryInfo.allocationSize = requirements.size;
	memoryInfo.memoryTypeIndex = FindMemoryType(requirements.memoryTypeBits);
	VkDeviceMemory memory = VK_NULL_HANDLE;
	CHECK(vkAllocateMemory(device, &memoryInfo, nullptr, &memory) == VK_SUCCESS);
	vkBindBufferMemory(device, buffer, memory, 0);

	VkCommandPoolCreateInfo poolInfo = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	poolInfo.queueFamilyIndex = g_context.queue_family_index;
	VkCommandPool pool = VK_NULL_HANDLE;
	CHECK(vkCreateCommandPool(device, &poolInfo, nullptr, &pool) == VK_SUCCESS);
	VkCommandBufferAllocateInfo commandsInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	commandsInfo.commandPool = pool;
	commandsInfo.commandBufferCount = 1;
	VkCommandBuffer commands = VK_NULL_HANDLE;
	CHECK(vkAllocateCommandBuffers(device, &commandsInfo, &commands) == VK_SUCCESS);

	VkCommandBufferBeginInfo beginInfo = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	vkBeginCommandBuffer(commands, &beginInfo);
	VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	barrier.image = g_image.create_info.image;
	barrier.subresourceRange = g_image.create_info.subresourceRange;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.oldLayout = g_image.image_layout;
	barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
	barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
	VkBufferImageCopy copy = {};
	copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
	copy.imageExtent = {result.width, result.height, 1};
	vkCmdCopyImageToBuffer(commands, g_image.create_info.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
	std::swap(barrier.oldLayout, barrier.newLayout);
	std::swap(barrier.srcAccessMask, barrier.dstAccessMask);
	vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
	vkEndCommandBuffer(commands);

	VkSubmitInfo submitInfo = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submitInfo.commandBufferCount = 1;
	submitInfo.pCommandBuffers = &commands;
	{
		std::lock_guard lock(g_queueMutex);
		CHECK(vkQueueSubmit(g_context.queue, 1, &submitInfo, VK_NULL_HANDLE) == VK_SUCCESS);
		vkQueueWaitIdle(g_context.queue);
	}
	void* mapped = nullptr;
	CHECK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS);
	memcpy(result.pixels.data(), mapped, result.pixels.size());
	vkDestroyCommandPool(device, pool, nullptr);
	vkDestroyBuffer(device, buffer, nullptr);
	vkFreeMemory(device, memory, nullptr);
	return result;
}

static bool IsColor(const uint8_t* pixel, int r, int g, int b)
{
	return (abs(pixel[0] - r) <= 2) && (abs(pixel[1] - g) <= 2) && (abs(pixel[2] - b) <= 2);
}

//The scenes on their background, at a multiple of the console's resolution
static void CheckScenes(const PICTURE& picture, uint32_t factor)
{
	CHECK(picture.width == 640 * factor);
	CHECK(picture.height == 448 * factor);
	CHECK(IsColor(picture.At(2 * factor, 2 * factor), 20, 20, 40));
	//The cyan rectangle at the bottom left
	CHECK(IsColor(picture.At(65 * factor, 390 * factor), 0, 255, 255));
	CHECK(g_geometry.base_width == picture.width);
	CHECK(g_geometry.base_height == picture.height);
}

static bool IsSame(const PICTURE& picture1, const PICTURE& picture2)
{
	return (picture1.width == picture2.width) && (picture1.height == picture2.height) && (picture1.pixels == picture2.pixels);
}

typedef std::vector<uint8_t> BYTES;
typedef std::map<std::string, BYTES> STATE_FILES;

static const char* const STATE_GS_RAM = "gs/ram";
static const size_t GS_PAGE_SIZE = 0x2000;

class CStateFile : public Framework::CZipFile
{
public:
	CStateFile(const std::string& name, const BYTES& data)
	    : CZipFile(name.c_str())
	    , m_data(data)
	{
	}

	void Write(Framework::CStream& stream) override
	{
		stream.Write(m_data.data(), m_data.size());
	}

private:
	const BYTES& m_data;
};

static STATE_FILES ReadState(const BYTES& state)
{
	Framework::CPtrStream stream(state.data(), state.size());
	Framework::CZipArchiveReader archive(stream);
	STATE_FILES result;
	for(const auto& [name, header] : archive.GetFileHeaders())
	{
		BYTES data(header.uncompressedSize);
		archive.BeginReadFile(name.c_str())->Read(data.data(), data.size());
		result[name] = std::move(data);
	}
	return result;
}

static BYTES WriteState(const STATE_FILES& files, size_t size)
{
	Framework::CMemStream stream;
	Framework::CZipArchiveWriter archive;
	for(const auto& [name, data] : files)
	{
		archive.InsertFile(std::make_unique<CStateFile>(name, data));
	}
	archive.Write(stream);
	CHECK(stream.GetSize() <= size);
	BYTES result(size);
	memcpy(result.data(), stream.GetBuffer(), stream.GetSize());
	return result;
}

static std::vector<size_t> FindEmptyGsPages(const BYTES& ram)
{
	std::vector<size_t> result;
	for(size_t page = 0; page < ram.size(); page += GS_PAGE_SIZE)
	{
		bool unused = true;
		for(size_t i = page; i < page + GS_PAGE_SIZE; i++)
		{
			unused &= (ram[i] == 0);
		}
		if(unused) result.push_back(page);
	}
	return result;
}

static uint8_t GetPattern(size_t address)
{
	return static_cast<uint8_t>((address * 31) + (address >> 13) + 1);
}

static int RunTest(const char* corePath, const char* gamePath)
{
	CORE core(corePath);

	//Older frontends get the same options in the older form
	g_optionsVersion = 0;
	core.retro_set_environment(&Environment);
	auto oldOptionValues = g_optionValues;
	g_options.clear();
	g_optionsVersion = 2;
	core.retro_set_environment(&Environment);
	CHECK(g_optionValues.size() == oldOptionValues.size());
	for(const auto& [key, values] : g_optionValues)
	{
		CHECK(oldOptionValues.count(key) && (oldOptionValues[key].size() == values.size()));
	}
	//The names saved configurations have
	CHECK(g_options.at("play_res_multi") == "1x");
	CHECK(g_options.at("play_bilinear_filtering") == "false");
	CHECK(g_options.at("play_renderer") == "auto");
	CHECK(g_options.at("play_audio_spublockcount") == "22");
	CHECK(g_options.count("play_system_language"));
	//The frontend's job
	CHECK(!g_options.count("play_ps2_limitframerate"));
	CHECK(!g_options.count("play_renderer_presentationmode"));

	core.retro_set_video_refresh(&VideoRefresh);
	core.retro_set_audio_sample([](int16_t, int16_t) {});
	core.retro_set_audio_sample_batch([](const int16_t*, size_t frames) { return frames; });
	core.retro_set_input_poll([]() {});
	core.retro_set_input_state([](unsigned, unsigned, unsigned, unsigned) -> int16_t { return 0; });
	core.retro_init();

	retro_game_info game = {};
	game.path = gamePath;
	CHECK(core.retro_load_game(&game));
	CHECK(g_negotiation && (g_hwRender.context_type == RETRO_HW_CONTEXT_VULKAN));
	if(!CreateInstance())
	{
		printf("No Vulkan device: skipped.\n");
		return RESULT_SKIPPED;
	}
	retro_system_av_info avInfo = {};
	core.retro_get_system_av_info(&avInfo);
	CreateContext();

	Run(core, 20);
	CHECK(g_frameCount >= 10);
	auto picture = ReadPicture();
	CheckScenes(picture, 1);
	CHECK(fabsf(g_geometry.aspect_ratio - (4.f / 3.f)) < 0.01f);

	//Options apply while the game runs
	SetOption("play_res_multi", "2x");
	SetOption("play_renderer_widescreen", "true");
	Run(core, 5);
	CheckScenes(ReadPicture(), 2);
	CHECK(fabsf(g_geometry.aspect_ratio - (16.f / 9.f)) < 0.01f);
	CHECK((g_geometry.base_width <= avInfo.geometry.max_width) && (g_geometry.base_height <= avInfo.geometry.max_height));
	SetOption("play_res_multi", "1x");
	SetOption("play_renderer_widescreen", "false");
	Run(core, 5);
	CHECK(IsSame(ReadPicture(), picture));

	BYTES state(core.retro_serialize_size());
	CHECK(core.retro_serialize(state.data(), state.size()));
	Run(core, 5);

	//The game draws everything again each frame. Mark the rest of GS memory.
	auto stateFiles = ReadState(state);
	auto& gsRam = stateFiles.at(STATE_GS_RAM);
	auto unusedPages = FindEmptyGsPages(gsRam);
	CHECK(!unusedPages.empty());
	for(auto page : unusedPages)
	{
		for(size_t i = page; i < page + GS_PAGE_SIZE; i++)
		{
			gsRam[i] = GetPattern(i);
		}
	}
	auto markedState = WriteState(stateFiles, state.size());
	//Returns the pages that are still marked
	auto getMarkedPages = [&]() {
		BYTES currentState(state.size());
		CHECK(core.retro_serialize(currentState.data(), currentState.size()));
		auto currentRam = ReadState(currentState).at(STATE_GS_RAM);
		std::vector<size_t> result;
		for(auto page : unusedPages)
		{
			bool marked = true;
			for(size_t i = page; i < page + GS_PAGE_SIZE; i++)
			{
				marked &= (currentRam[i] == GetPattern(i));
			}
			if(marked) result.push_back(page);
		}
		return result;
	};
	CHECK(core.retro_unserialize(markedState.data(), markedState.size()));
	Run(core, 5);
	//The others are buffers the game clears to 0
	unusedPages = getMarkedPages();
	printf("%zu pages of GS memory are unused.\n", unusedPages.size());
	CHECK(!unusedPages.empty());

	//The frontend makes a new device, such as for full screen
	DestroyContext();
	CreateContext();
	CHECK(getMarkedPages() == unusedPages);
	Run(core, 5);
	CHECK(IsSame(ReadPicture(), picture));

	CHECK(core.retro_unserialize(state.data(), state.size()));
	Run(core, 5);
	CHECK(IsSame(ReadPicture(), picture));

	core.retro_reset();
	Run(core, 20);
	CHECK(IsSame(ReadPicture(), picture));

	//Another game in the same session, which starts with a state
	DestroyContext();
	core.retro_unload_game();
	SetOption("play_res_multi", "4x");
	CHECK(core.retro_load_game(&game));
	CHECK(!core.retro_serialize(state.data(), state.size()));
	CreateContext();
	CHECK(core.retro_unserialize(state.data(), state.size()));
	Run(core, 5);
	CheckScenes(ReadPicture(), 4);

	//A frontend may also unload the game first
	core.retro_unload_game();
	DestroyContext();
	core.retro_deinit();
	vkDestroyInstance(g_instance, nullptr);
	return 0;
}

int main(int argc, char** argv)
{
	if(argc != 4)
	{
		fprintf(stderr, "Usage: LibretroTest <core> <game> <home directory, emptied>\n");
		return 1;
	}

	//The core keeps its files in there
	fs::path homePath = argv[3];
	fs::remove_all(homePath);
	fs::create_directories(homePath);
	setenv("HOME", homePath.c_str(), 1);
	unsetenv("XDG_CONFIG_HOME");
	unsetenv("XDG_DATA_HOME");

	//The configuration is written when the process ends
	auto child = fork();
	if(child == 0)
	{
		exit(RunTest(argv[1], argv[2]));
	}
	int status = 0;
	CHECK(waitpid(child, &status, 0) == child);
	if(!WIFEXITED(status))
	{
		fprintf(stderr, "Ended by signal %d.\n", WTERMSIG(status));
		return 1;
	}
	if(WEXITSTATUS(status) != 0) return WEXITSTATUS(status);

	//Other frontends share it, and didn't ask for the core's options
	unsigned configCount = 0;
	for(const auto& entry : fs::recursive_directory_iterator(homePath))
	{
		if(entry.path().filename() != "config.xml") continue;
		configCount++;
		std::ifstream stream(entry.path());
		std::stringstream config;
		config << stream.rdbuf();
		for(auto expected : {"Name=\"renderer.opengl.resfactor\" Type=\"integer\" Value=\"1\"", "Name=\"ps2.limitframerate\" Type=\"boolean\" Value=\"true\""})
		{
			if(config.str().find(expected) == std::string::npos)
			{
				fprintf(stderr, "Not in config.xml: %s\n", expected);
				return 1;
			}
		}
	}
	CHECK(configCount == 1);
	printf("Passed.\n");
	return 0;
}
