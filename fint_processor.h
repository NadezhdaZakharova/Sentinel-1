#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdint>
#include <string>
#include <windows.h>

// Тропосферная коррекция: *_fint (complex float) + *_srdem (float, высоты, м) -> *_corr_fint, *_screen_fint
bool ProcessTropoScreen(const wchar_t* interferogramPath,
                        const wchar_t* demPath,
                        const wchar_t* outputCorrectedPath,
                        const wchar_t* outputPhaseScreenPath,
                        double tempDay1, double presDay1, double humiDay1,
                        double tempDay2, double presDay2, double humiDay2,
                        double viewAngle);

bool GetFintDimensions(const wchar_t* fintPath, uint32_t& outWidth, uint32_t& outHeight);

bool BuildSrdemPathFromFint(const wchar_t* fintPath,
                            wchar_t* srdemPath,
                            size_t srdemPathCount);

bool PathEndsWithSrdemSuffix(const wchar_t* path);

bool BuildFintOutputPaths(const wchar_t* fintPath,
                          wchar_t* correctedPath,
                          size_t correctedPathCount,
                          wchar_t* screenPath,
                          size_t screenPathCount);

bool PathEndsWithFintSuffix(const wchar_t* path);

std::wstring GetLastTropoError();

bool RunTropoSelfTests(std::wstring& outError);

typedef void (*TropoProgressFn)(int percent, void* ctx);
void SetTropoProgressCallback(TropoProgressFn fn, void* ctx);
