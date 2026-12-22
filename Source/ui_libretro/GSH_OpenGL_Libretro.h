#pragma once

#include "GSH_Libretro.h"
#include "gs/GSH_OpenGL/GSH_OpenGL.h"

class CGSH_OpenGL_Libretro : public CGSH_Libretro<CGSH_OpenGL>
{
public:
	static FactoryFunction GetFactoryFunction();

	void ReleaseContext() override;
	void RestoreContext() override;

protected:
	void InitializeImpl() override;
	void FlipImpl(const DISPLAY_INFO&) override;
	void PresentBackbuffer() override;

private:
	LIBRETRO_PICTURE m_picture;
};
