#pragma once
#include "Models/Files.h"
#include <windows.h>
#include <shellapi.h>
std::vector<fs::path> pick(HWND, bool directory, bool many, S last);
void clipboard(HWND, S);
int popup(HWND, const Args &);
bool vmActive();
