#pragma once

#include <windows.h>

namespace mimora::windows_camera {

// Creates the object that Windows asks for the camera, an IMFActivate.
HRESULT createActivate(REFIID id, void** result);

}  // namespace mimora::windows_camera
