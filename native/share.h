#pragma once
#include "base.h"
#include <objidl.h>

namespace fc {
void copyRecording(HWND owner,const fs::path& path);
void dragRecording(HWND owner,const fs::path& path);
ComPtr<IDataObject> recordingDataObject(const fs::path& path);
}
