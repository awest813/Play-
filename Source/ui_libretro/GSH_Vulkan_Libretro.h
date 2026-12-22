#pragma once

#include <vector>
#include "GSH_Libretro.h"
#include "gs/GSH_Vulkan/GSH_Vulkan.h"
#include "libretro_vulkan.h"

//Draws with the frontend's Vulkan device, which the core creates for it with
//what the renderer needs (the negotiation interface), and gives it the image
//of each frame to sample.
class CGSH_Vulkan_Libretro : public CGSH_Libretro<CGSH_Vulkan>
{
public:
	static FactoryFunction GetFactoryFunction();
	//For RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE
	static const retro_hw_render_context_negotiation_interface_vulkan* GetNegotiationInterface();
	//The interface of the frontend's context, valid from context_reset to
	//context_destroy. False if it can't be used.
	static bool SetRenderInterface(const retro_hw_render_interface*);

	void ReleaseContext() override;
	void RestoreContext() override;

protected:
	void InitializeImpl() override;
	void FlipImpl(const DISPLAY_INFO&) override;
	void PresentBackbuffer() override;
	void OverrideDeviceFunctions(Framework::Vulkan::CDevice&) override;

private:
	std::vector<uint8> m_savedRam;
	LIBRETRO_PICTURE m_picture;
	//The frontend keeps using it until it gets another one
	retro_vulkan_image m_image = {};
};
