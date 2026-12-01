#pragma once
#include <windows.h>
#include <string>

bool SaveBitmapAsPng(HBITMAP bitmap, const std::wstring& path);
