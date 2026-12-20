//
// Created by PinkySmile on 10/01/2026.
//

#include "Resources/MSVCMacros.hpp"
#include "Data/DetMath.hpp"

#ifdef __linux__
#include <X11/Xlib.h>

void MYDLL_API libraryInit()
{
	XInitThreads();
	Math::init();
}
#else
void MYDLL_API libraryInit()
{
	Math::init();
}
#endif