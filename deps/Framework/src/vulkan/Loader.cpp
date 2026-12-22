#ifdef _WIN32
#include <Windows.h>
#include <tchar.h>
#else
#include <dlfcn.h>
#endif
#include <stdexcept>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>
#include "vulkan/Loader.h"
#include "string_format.h"

using namespace Framework::Vulkan;

CLoader::CLoader()
{
	LoadLibrary();
}

void* CLoader::GetLibraryProcAddr(const char* procName)
{
#ifdef _WIN32
	return GetProcAddress(m_vulkanModule, procName);
#else
	return dlsym(m_vulkanDl, procName);
#endif
}

uint32_t CLoader::GetInstanceApiVersion()
{
	auto enumerateInstanceVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceVersion"));
	if(!enumerateInstanceVersion) return VK_API_VERSION_1_0;
	uint32_t version = VK_API_VERSION_1_0;
	if(enumerateInstanceVersion(&version) != VK_SUCCESS) return VK_API_VERSION_1_0;
	return version;
}

bool CLoader::IsInstanceLayerPresent(const char* layerName)
{
	uint32_t layerCount = 0;
	auto result = vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
	CHECKVULKANERROR(result);

	std::vector<VkLayerProperties> layers;
	layers.resize(layerCount);
	result = vkEnumerateInstanceLayerProperties(&layerCount, layers.data());
	CHECKVULKANERROR(result);

	auto layer = std::find_if(std::begin(layers), std::end(layers), [&](const auto& layer) { return !strcmp(layerName, layer.layerName); });
	return layer != std::end(layers);
}

bool CLoader::IsInstanceExtensionPresent(const char* extensionName)
{
	uint32_t extensionCount = 0;
	auto result = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, nullptr);
	CHECKVULKANERROR(result);

	std::vector<VkExtensionProperties> extensions;
	extensions.resize(extensionCount);
	result = vkEnumerateInstanceExtensionProperties(nullptr, &extensionCount, extensions.data());
	CHECKVULKANERROR(result);

	auto extension = std::find_if(std::begin(extensions), std::end(extensions), [&](const auto& extension) { return !strcmp(extensionName, extension.extensionName); });
	return extension != std::end(extensions);
}

void CLoader::LoadLibrary()
{
#ifdef _WIN32
	assert(m_vulkanModule == NULL);

	m_vulkanModule = ::LoadLibrary(_T("vulkan-1.dll"));
	if(m_vulkanModule == NULL)
	{
		throw std::runtime_error("Failed to load Vulkan library.");
	}

#else
	assert(m_vulkanDl == nullptr);
	
	std::vector<std::string> libPaths;
#ifdef __APPLE__
	libPaths.push_back("@executable_path/../Resources/libMoltenVK.dylib");
	libPaths.push_back("@executable_path/libMoltenVK.dylib");
	libPaths.push_back("@executable_path/Frameworks/MoltenVK.framework/MoltenVK");
	libPaths.push_back("@executable_path/Contents/Frameworks/MoltenVK.framework/MoltenVK");
	//Programs outside an app bundle, such as the tests
	if(auto sdkPath = getenv("VULKAN_SDK"))
	{
		libPaths.push_back(std::string(sdkPath) + "/lib/libMoltenVK.dylib");
	}
#else
	libPaths.push_back("libvulkan.so");
	libPaths.push_back("libvulkan.so.1");
#endif
	
	for(const auto& libPath : libPaths)
	{
		m_vulkanDl = dlopen(libPath.c_str(), RTLD_NOW | RTLD_LOCAL);
		if(m_vulkanDl)
		{
			break;
		}
		printf("Warning: Failed attempt to load Vulkan library from '%s': %s.\n", libPath.c_str(), dlerror());
	}

	if(!m_vulkanDl)
	{
		throw std::runtime_error("Failed to find an appropriate Vulkan library to load.");
	}
#endif

	vkCreateInstance                       = reinterpret_cast<PFN_vkCreateInstance>(GetLibraryProcAddr("vkCreateInstance"));
	vkGetInstanceProcAddr                  = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetLibraryProcAddr("vkGetInstanceProcAddr"));
	vkEnumerateInstanceLayerProperties     = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(GetLibraryProcAddr("vkEnumerateInstanceLayerProperties"));
	vkEnumerateInstanceExtensionProperties = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(GetLibraryProcAddr("vkEnumerateInstanceExtensionProperties"));
}
