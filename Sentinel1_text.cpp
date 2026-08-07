#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <commctrl.h>
#include <commdlg.h>
#include <wctype.h>
#include <cstdint>
#include <string>
#include "menu.h"
#include "fint_processor.h"

#define WM_TROPO_PROGRESS (WM_APP + 1)
#define WM_TROPO_DONE     (WM_APP + 2)

static bool PathEndsWith(const wchar_t* path, const wchar_t* suffix) {
	if (!path || !suffix) return false;
	const size_t plen = wcslen(path);
	const size_t slen = wcslen(suffix);
	if (plen < slen) return false;
	return _wcsicmp(path + plen - slen, suffix) == 0;
}

WCHAR szWinName[] = L"Sentinel1";
WCHAR szFileName_int[_MAX_PATH], szFileName_DEM[_MAX_PATH], szFileName_cor[_MAX_PATH], szFileName_APS[_MAX_PATH];
WCHAR szFileTitle_int[_MAX_PATH], szFileTitle_DEM[_MAX_PATH], szFileTitle_cor[_MAX_PATH], szFileTitle_APS[_MAX_PATH];
double temp_int = 0.0, pres_int = 0.0, humi_int = 0.0;
double temp_dem = 0.0, pres_dem = 0.0, humi_dem = 0.0;
double viewAngle = 0.0;
static bool g_hasPrevParams = false;
static wchar_t g_prevEb1[64] = L"";
static wchar_t g_prevEb2[64] = L"";
static wchar_t g_prevEb3[64] = L"";
static wchar_t g_prevEb4[64] = L"";
static wchar_t g_prevEb5[64] = L"";
static wchar_t g_prevEb6[64] = L"";
static wchar_t g_prevEb7[64] = L"";
OPENFILENAMEW ofn_int, ofn_DEM, ofn_cor, ofn_APS;
HINSTANCE hInst;

BOOL CALLBACK DialogFunc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK WindowFunc (HWND, UINT, WPARAM, LPARAM);

struct TropoThreadParams {
	HWND hDlg;
	const wchar_t *intPath, *demPath, *corPath, *apsPath;
	double t1, p1, h1, t2, p2, h2;
	double angle;
};

static DWORD WINAPI TropoThreadProc(LPVOID param) {
	TropoThreadParams* p = (TropoThreadParams*)param;
	BOOL ok = ProcessTropoScreen(p->intPath, p->demPath, p->corPath, p->apsPath,
		p->t1, p->p1, p->h1, p->t2, p->p2, p->h2, p->angle) ? TRUE : FALSE;
	SetTropoProgressCallback(NULL, NULL);
	if (p->hDlg && IsWindow(p->hDlg)) {
		PostMessageW(p->hDlg, WM_TROPO_DONE, (WPARAM)ok, 0);
	}
	return 0;
}

static void GetFileExtensionOrDefault(const wchar_t* path, wchar_t* outExt, size_t outExtCount)
{
	if (!outExt || outExtCount == 0) {
		return;
	}
	outExt[0] = L'\0';
	if (!path) {
		wcscpy_s(outExt, outExtCount, L".tif");
		return;
	}
	wchar_t ext[_MAX_EXT] = L"";
	_wsplitpath_s(path, nullptr, 0, nullptr, 0, nullptr, 0, ext, _MAX_EXT);
	if (ext[0] == L'\0') {
		wcscpy_s(outExt, outExtCount, L".tif");
	} else {
		wcscpy_s(outExt, outExtCount, ext);
	}
}

static void BuildSaveFilterForExt(const wchar_t* extWithDot, wchar_t* outFilter, size_t outFilterCount)
{
	if (!outFilter || outFilterCount == 0) {
		return;
	}
	const wchar_t* ext = (extWithDot && extWithDot[0] != L'\0') ? extWithDot : L".tif";
	// Формат: "Files (*.ext)\0*.ext\0All files (*.*)\0*.*\0"
	wchar_t* cursor = outFilter;
	size_t remaining = outFilterCount;
	int written = swprintf_s(cursor, remaining, L"Files (*%s)", ext);
	if (written < 0) {
		outFilter[0] = L'\0';
		return;
	}
	cursor += written + 1;
	remaining = (cursor >= outFilter + outFilterCount) ? 0 : outFilterCount - (cursor - outFilter);
	written = swprintf_s(cursor, remaining, L"*%s", ext);
	if (written < 0) {
		outFilter[0] = L'\0';
		return;
	}
	cursor += written + 1;
	remaining = (cursor >= outFilter + outFilterCount) ? 0 : outFilterCount - (cursor - outFilter);
	written = swprintf_s(cursor, remaining, L"All files (*.*)");
	if (written < 0) {
		outFilter[0] = L'\0';
		return;
	}
	cursor += written + 1;
	remaining = (cursor >= outFilter + outFilterCount) ? 0 : outFilterCount - (cursor - outFilter);
	written = swprintf_s(cursor, remaining, L"*.*");
	if (written < 0) {
		outFilter[0] = L'\0';
		return;
	}
	cursor += written + 1;
	if (cursor < outFilter + outFilterCount) {
		*cursor = L'\0';
	}
}

static bool TryParseDouble(HWND hwnd, int controlId, const wchar_t* fieldName, double& outValue) {
	wchar_t buf[64] = L"";
	GetDlgItemTextW(hwnd, controlId, buf, 64);

	wchar_t* start = buf;
	while (*start && iswspace(*start)) {
		++start;
	}
	if (*start == L'\0') {
		wchar_t msg[256] = L"";
		swprintf_s(msg, L"Поле \"%s\" пустое.", fieldName);
		MessageBoxW(hwnd, msg, L"Ошибка ввода", MB_OK | MB_ICONWARNING);
		return false;
	}

	for (wchar_t* p = start; *p; ++p) {
		if (*p == L',') {
			*p = L'.';
		}
	}

	wchar_t* endptr = nullptr;
	outValue = wcstod(start, &endptr);
	while (endptr && iswspace(*endptr)) {
		++endptr;
	}
	if (endptr == start || (endptr && *endptr != L'\0')) {
		wchar_t msg[256] = L"";
		swprintf_s(msg, L"Некорректное число в поле \"%s\".", fieldName);
		MessageBoxW(hwnd, msg, L"Ошибка ввода", MB_OK | MB_ICONWARNING);
		return false;
	}

	return true;
}

static bool CheckRequiredDlls() {
	return true;
}
int WINAPI wWinMain(_In_ HINSTANCE hThisInst,
					_In_opt_ HINSTANCE hPrevInst,
                     _In_ LPWSTR lpszArgs,
                     _In_ int nWinMode)
{
	if (!CheckRequiredDlls()) {
		return 0;
	}
HWND hwnd;
MSG msg;
	WNDCLASSW wcl;
HACCEL hAccel;
 
//definition of a window class
wcl.hInstance=hThisInst;
wcl.lpszClassName=szWinName;
wcl.lpfnWndProc=WindowFunc;
wcl.style=0;
wcl.hIcon=LoadIcon (NULL, IDI_APPLICATION);
wcl.hCursor=LoadCursor (NULL, IDC_ARROW);
wcl.lpszMenuName=L"MAINMENU";
wcl.cbClsExtra=0;
wcl.cbWndExtra=0;
wcl.hbrBackground= (HBRUSH)GetStockObject (WHITE_BRUSH);

if (!RegisterClassW (&wcl)) return 0;

//window creation
hwnd=CreateWindowW (szWinName,
L"Sentinel-1 — Atmospheric Phase Screen",
	WS_OVERLAPPEDWINDOW,
   CW_USEDEFAULT,
   CW_USEDEFAULT,
   CW_USEDEFAULT,
   CW_USEDEFAULT,
   HWND_DESKTOP,
   NULL,
   hThisInst,
   NULL);

hInst=hThisInst;

hAccel=LoadAcceleratorsW (hThisInst, L"MAINMENU");

InitCommonControls();

//show window and redraw content
ShowWindow (hwnd,nWinMode);
UpdateWindow (hwnd);

//start of the messages processing cycle
while (GetMessage (&msg, NULL,0,0))
	{
   if(!TranslateAccelerator (hwnd, hAccel, &msg))
		{
		TranslateMessage (&msg);
		DispatchMessage (&msg);
		}
   }
return (int)msg.wParam;
}

LRESULT CALLBACK WindowFunc (HWND hwnd, UINT message,
										WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_COMMAND:
   		switch(LOWORD(wParam))
   		{
   		case IDM_CHOOSE:
			while (true)
			{
				// ��� 1: ����� ���������������
				ofn_int.lStructSize=sizeof(OPENFILENAMEW);
				ofn_int.hwndOwner=GetActiveWindow();
				ofn_int.lpstrFilter=L"Interferogram (*_fint)\0*_fint\0All files (*.*)\0*.*\0";
				ofn_int.lpstrCustomFilter=NULL;
				ofn_int.nMaxCustFilter=40;
				ofn_int.nFilterIndex=1;
				ofn_int.lpstrFile=szFileName_int;
				ofn_int.nMaxFile=_MAX_PATH;
				ofn_int.lpstrInitialDir=NULL;
				ofn_int.lpstrFileTitle=szFileTitle_int;
				ofn_int.nMaxFileTitle=_MAX_PATH;
				ofn_int.lpstrTitle=L"Выбор интерферограммы (*_fint)";
				ofn_int.lpstrDefExt=L"";
				ofn_int.Flags=OFN_FILEMUSTEXIST;
				if (!GetOpenFileNameW(&ofn_int)) 
					break;
				if (GetFileAttributesW(szFileName_int) == INVALID_FILE_ATTRIBUTES) {
					MessageBoxW(hwnd, L"Не удалось открыть файл интерферограммы", L"Ошибка", MB_ICONERROR);
					break;
				}
				if (!PathEndsWithFintSuffix(szFileName_int)) {
					MessageBoxW(hwnd, L"Имя файла интерферограммы должно оканчиваться на _fint (без расширения).", L"Ошибка", MB_OK | MB_ICONWARNING);
					break;
				}
				{
					wchar_t hdrPath[_MAX_PATH] = L"";
					wcscpy_s(hdrPath, szFileName_int);
					wcscat_s(hdrPath, L".hdr");
					if (GetFileAttributesW(hdrPath) == INVALID_FILE_ATTRIBUTES) {
						MessageBoxW(hwnd, L"Не найден файл заголовка .hdr рядом с интерферограммой.", L"Ошибка", MB_OK | MB_ICONWARNING);
						break;
					}
				}
				
				// ��� 2: ����� ���
				if (!BuildSrdemPathFromFint(szFileName_int, szFileName_DEM, _MAX_PATH)) {
					MessageBoxW(hwnd, L"Не удалось сформировать имя файла ЦМР (_srdem).", L"Ошибка", MB_OK | MB_ICONWARNING);
					break;
				}
				if (GetFileAttributesW(szFileName_DEM) == INVALID_FILE_ATTRIBUTES) {
					wchar_t msg[512] = L"";
					swprintf_s(msg, L"Не найден файл ЦМР:\n%s\n\nОжидается тот же каталог и префикс имени, суффикс _srdem.", szFileName_DEM);
					MessageBoxW(hwnd, msg, L"Ошибка", MB_OK | MB_ICONWARNING);
					break;
				}
				{
					uint32_t w = 0, h = 0;
					if (!GetFintDimensions(szFileName_int, w, h)) {
						MessageBoxW(hwnd, L"Не удалось прочитать размеры из .hdr интерферограммы.", L"Ошибка", MB_OK | MB_ICONWARNING);
						break;
					}
					const uint64_t demBytes = static_cast<uint64_t>(w) * h * sizeof(float);
					WIN32_FILE_ATTRIBUTE_DATA fad = {};
					if (!GetFileAttributesExW(szFileName_DEM, GetFileExInfoStandard, &fad)) {
						break;
					}
					ULARGE_INTEGER sz;
					sz.LowPart = fad.nFileSizeLow;
					sz.HighPart = fad.nFileSizeHigh;
					if (sz.QuadPart < demBytes) {
						MessageBoxW(hwnd, L"Размер файла _srdem меньше samples*lines*sizeof(float).", L"Ошибка", MB_OK | MB_ICONWARNING);
						break;
					}
				}

				// ��� 3: ������� ������ ��� ����� �������� ������
				// ������ ����������� ����� ����� ��������� �������� ����� ������
				// ��������� ����� ����������� ������ ������� ��� ������� �����
				{
					INT_PTR dialogResult = DialogBoxW(hInst, L"DBWEATHER", hwnd, (DLGPROC)DialogFunc);
					if (dialogResult == 1) {
						// Обработка завершена успешно
						break;
					}
					if (dialogResult == 2) {
						// Пользователь запросил возврат к выбору файлов
						continue;
					}
					// Отмена или закрытие диалога
					break;
				}
				
				break;
			}
			break;
		case IDM_EXIT:
			PostQuitMessage (0);
	        break;
		case IDM_HELP:
			MessageBoxW(hwnd,
				L"Sentinel1 — тропосферная коррекция InSAR (Sentinel-1).\n\n"
				L"Шаги:\n"
				L"1. Файл → Открыть — интерферограмма *_fint;\n"
				L"   ЦМР *_srdem (float, высоты в м) подбирается автоматически.\n"
				L"2. Погодные данные для двух дат.\n"
				L"3. Угол обзора: 0…89.9° (брать из папки annotation исходных данных)\n"
				L"4. «Старт» - запуск вычислений.",
				L"Помощь", MB_OK);
			break;
	   }
		break;

   //finishing the program
	case WM_DESTROY:
   		PostQuitMessage (0);
	    break;

	default:
	   return DefWindowProc (hwnd, message, wParam, lParam);
	}
return 0;
}

BOOL CALLBACK DialogFunc(HWND hdwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
 static HWND hwndPB;
 static HWND hEboxWnd1;
 static HWND hEboxWnd2;
 static HWND hEboxWnd3;
 static HWND hEboxWnd4;
 static HWND hEboxWnd5;
 static HWND hEboxWnd6;
 static HWND hEboxWnd7;
 static bool s_processingInProgress = false;
 switch (message)
	{
	 case WM_CLOSE:
		if (s_processingInProgress) {
			MessageBoxW(hdwnd, L"Идёт обработка. Дождитесь завершения.", L"Ожидание", MB_OK | MB_ICONINFORMATION);
			return 1;
		}
		break;

	 case WM_INITDIALOG:
		hEboxWnd1=GetDlgItem (hdwnd, ID_EB1);
		hEboxWnd2=GetDlgItem (hdwnd, ID_EB2);
		hEboxWnd3=GetDlgItem (hdwnd, ID_EB3);
		hEboxWnd4=GetDlgItem (hdwnd, ID_EB4);
		hEboxWnd5=GetDlgItem (hdwnd, ID_EB5);
		hEboxWnd6=GetDlgItem (hdwnd, ID_EB6);
		hEboxWnd7=GetDlgItem (hdwnd, ID_EB7);
		
		// �������� Progress bar �� �������
		hwndPB = GetDlgItem(hdwnd, ID_STATIC1);
		if (hwndPB) {
			SendMessage(hwndPB, PBM_SETRANGE, 0, (LPARAM)MAKELONG(0,100));
			SendMessage(hwndPB, PBM_SETPOS, 0, 0);
		}
		if (g_hasPrevParams) {
			SetWindowTextW(hEboxWnd1, g_prevEb1);
			SetWindowTextW(hEboxWnd2, g_prevEb2);
			SetWindowTextW(hEboxWnd3, g_prevEb3);
			SetWindowTextW(hEboxWnd5, g_prevEb5);
			SetWindowTextW(hEboxWnd6, g_prevEb6);
			SetWindowTextW(hEboxWnd7, g_prevEb7);
			SetWindowTextW(hEboxWnd4, g_prevEb4);
		}
		{
			HWND hTip = CreateWindowExW(0, TOOLTIPS_CLASSW, NULL, WS_POPUP | TTS_ALWAYSTIP,
				CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
				hdwnd, NULL, hInst, NULL);
			if (hTip) {
				SetWindowPos(hTip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
				static const struct { int id; const wchar_t* text; } tips[] = {
					{ID_EB1, L"Температура (-80…60 °C)"},
					{ID_EB2, L"Давление (мм рт. ст., > 0)"},
					{ID_EB3, L"Влажность (0…100 %)"},
					{ID_EB5, L"Температура (-80…60 °C)"},
					{ID_EB6, L"Давление (мм рт. ст., > 0)"},
					{ID_EB7, L"Влажность (0…100 %)"},
					{ID_EB4, L"Угол обзора (0…89.9°)"},
				};
				for (size_t i = 0; i < sizeof(tips)/sizeof(tips[0]); i++) {
					HWND hCtrl = GetDlgItem(hdwnd, tips[i].id);
					if (hCtrl) {
						TOOLINFOW ti = {};
						ti.cbSize = sizeof(ti);
						ti.hwnd = hdwnd;
						ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
						ti.uId = (UINT_PTR)hCtrl;
						ti.lpszText = (LPWSTR)tips[i].text;
						SendMessageW(hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
					}
				}
			}
		}
		return 1;
	 
	 case WM_COMMAND:
		 switch(LOWORD (wParam))
		   {	
		    case IDCANCEL:
				if (s_processingInProgress) {
					MessageBoxW(hdwnd, L"Идёт обработка. Дождитесь завершения.", L"Ожидание", MB_OK | MB_ICONINFORMATION);
					return 1;
				}
				EndDialog(hdwnd,0);
				return 1;
			case ID_BACK:
				if (s_processingInProgress) {
					MessageBoxW(hdwnd, L"Идёт обработка. Дождитесь завершения.", L"Ожидание", MB_OK | MB_ICONINFORMATION);
					return 1;
				}
				GetDlgItemTextW(hdwnd, ID_EB1, g_prevEb1, 64);
				GetDlgItemTextW(hdwnd, ID_EB2, g_prevEb2, 64);
				GetDlgItemTextW(hdwnd, ID_EB3, g_prevEb3, 64);
				GetDlgItemTextW(hdwnd, ID_EB5, g_prevEb5, 64);
				GetDlgItemTextW(hdwnd, ID_EB6, g_prevEb6, 64);
				GetDlgItemTextW(hdwnd, ID_EB7, g_prevEb7, 64);
				GetDlgItemTextW(hdwnd, ID_EB4, g_prevEb4, 64);
				if (g_prevEb1[0] != L'\0' || g_prevEb2[0] != L'\0' || g_prevEb3[0] != L'\0' ||
					g_prevEb5[0] != L'\0' || g_prevEb6[0] != L'\0' || g_prevEb7[0] != L'\0' ||
					g_prevEb4[0] != L'\0') {
					g_hasPrevParams = true;
				}
				EndDialog(hdwnd,2);
				return 1;
			case ID_CLEAR:
				if (s_processingInProgress) {
					MessageBoxW(hdwnd, L"Идёт обработка. Дождитесь завершения.", L"Ожидание", MB_OK | MB_ICONINFORMATION);
					return 1;
				}
				SetWindowTextW(hEboxWnd1, L"");
				SetWindowTextW(hEboxWnd2, L"");
				SetWindowTextW(hEboxWnd3, L"");
				SetWindowTextW(hEboxWnd5, L"");
				SetWindowTextW(hEboxWnd6, L"");
				SetWindowTextW(hEboxWnd7, L"");
				SetWindowTextW(hEboxWnd4, L"");
				g_hasPrevParams = false;
				g_prevEb1[0] = L'\0'; g_prevEb2[0] = L'\0'; g_prevEb3[0] = L'\0';
				g_prevEb5[0] = L'\0'; g_prevEb6[0] = L'\0'; g_prevEb7[0] = L'\0';
				g_prevEb4[0] = L'\0';
				temp_int = pres_int = humi_int = 0.0;
				temp_dem = pres_dem = humi_dem = 0.0;
				viewAngle = 0.0;
				return 1;
			case ID_START:
				// Читаем и проверяем параметры из формы
				if (!TryParseDouble(hdwnd, ID_EB1, L"Температура (интерферограмма)", temp_int) ||
					!TryParseDouble(hdwnd, ID_EB2, L"Давление (интерферограмма)", pres_int) ||
					!TryParseDouble(hdwnd, ID_EB3, L"Влажность (интерферограмма)", humi_int) ||
					!TryParseDouble(hdwnd, ID_EB5, L"Температура (ЦМР)", temp_dem) ||
					!TryParseDouble(hdwnd, ID_EB6, L"Давление (ЦМР)", pres_dem) ||
					!TryParseDouble(hdwnd, ID_EB7, L"Влажность (ЦМР)", humi_dem) ||
					!TryParseDouble(hdwnd, ID_EB4, L"Угол обзора", viewAngle)) {
					return 1;
				}
				auto invalid = [&](const wchar_t* msg) {
					MessageBoxW(hdwnd, msg, L"Ошибка ввода", MB_OK | MB_ICONWARNING);
					return 1;
				};
				if (viewAngle <= 0.0 || viewAngle >= 89.9) {
					return invalid(L"Угол обзора должен быть в диапазоне от 0 до 89.9 градусов.");
				}
				if (pres_int <= 0.0 || pres_dem <= 0.0) {
					return invalid(L"Давление должно быть больше 0.");
				}
				if (humi_int < 0.0 || humi_int > 100.0 || humi_dem < 0.0 || humi_dem > 100.0) {
					return invalid(L"Влажность должна быть в диапазоне от 0 до 100 %.");
				}
				if (temp_int < -80.0 || temp_int > 60.0 || temp_dem < -80.0 || temp_dem > 60.0) {
					return invalid(L"Температура должна быть в диапазоне от -80 до 60 °C.");
				}
				GetDlgItemTextW(hdwnd, ID_EB1, g_prevEb1, 64);
				GetDlgItemTextW(hdwnd, ID_EB2, g_prevEb2, 64);
				GetDlgItemTextW(hdwnd, ID_EB3, g_prevEb3, 64);
				GetDlgItemTextW(hdwnd, ID_EB5, g_prevEb5, 64);
				GetDlgItemTextW(hdwnd, ID_EB6, g_prevEb6, 64);
				GetDlgItemTextW(hdwnd, ID_EB7, g_prevEb7, 64);
				GetDlgItemTextW(hdwnd, ID_EB4, g_prevEb4, 64);
				g_hasPrevParams = true;
				// ��������� ������ ����� �� ����� ���������
				EnableWindow(GetDlgItem(hdwnd, ID_START), FALSE);
				EnableWindow(GetDlgItem(hdwnd, IDCANCEL), FALSE);
				
				if (!BuildFintOutputPaths(szFileName_int, szFileName_cor, _MAX_PATH, szFileName_APS, _MAX_PATH)) {
					MessageBoxW(hdwnd, L"Не удалось сформировать имена выходных файлов.", L"Ошибка", MB_OK | MB_ICONERROR);
					EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
					EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
					return 1;
				}

				// Шаг 1: выбрать файл для карты коррекции
				ofn_cor.lStructSize = sizeof(OPENFILENAMEW);
				ofn_cor.hwndOwner = hdwnd;
				ofn_cor.lpstrFilter = L"Corrected (*_corr_fint)\0*_corr_fint\0All files (*.*)\0*.*\0";
				ofn_cor.lpstrCustomFilter = NULL;
				ofn_cor.nMaxCustFilter = 40;
				ofn_cor.nFilterIndex = 1;
				ofn_cor.lpstrFile = szFileName_cor;
				ofn_cor.nMaxFile = _MAX_PATH;
				ofn_cor.lpstrInitialDir = NULL;
				ofn_cor.lpstrFileTitle = szFileTitle_cor;
				ofn_cor.nMaxFileTitle = _MAX_PATH;
				ofn_cor.lpstrTitle = L"Сохранить корректированную интерферограмму (*_corr_fint)";
				ofn_cor.lpstrDefExt = L"";
				ofn_cor.Flags = OFN_OVERWRITEPROMPT;
				if (!GetSaveFileNameW(&ofn_cor))
				{
					EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
					EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
					return 1;
				}
				if (_wcsicmp(szFileName_cor, szFileName_int) == 0 || _wcsicmp(szFileName_cor, szFileName_DEM) == 0) {
					MessageBoxW(hdwnd, L"Выходной файл не должен совпадать с входным.\nВыберите другое имя для карты коррекции.", L"Предупреждение", MB_OK | MB_ICONWARNING);
					EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
					EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
					return 1;
				}

				// Шаг 2: выбрать файл для фазового экрана
				while (true) {
					ofn_APS.lStructSize = sizeof(OPENFILENAMEW);
					ofn_APS.hwndOwner = hdwnd;
					ofn_APS.lpstrFilter = L"Phase screen (*_screen_fint)\0*_screen_fint\0All files (*.*)\0*.*\0";
					ofn_APS.lpstrCustomFilter = NULL;
					ofn_APS.nMaxCustFilter = 40;
					ofn_APS.nFilterIndex = 1;
					ofn_APS.lpstrFile = szFileName_APS;
					ofn_APS.nMaxFile = _MAX_PATH;
					ofn_APS.lpstrInitialDir = NULL;
					ofn_APS.lpstrFileTitle = szFileTitle_APS;
					ofn_APS.nMaxFileTitle = _MAX_PATH;
					ofn_APS.lpstrTitle = L"Сохранить фазовый экран (*_screen_fint)";
					ofn_APS.lpstrDefExt = L"";
					ofn_APS.Flags = OFN_OVERWRITEPROMPT;
					if (!GetSaveFileNameW(&ofn_APS))
					{
						EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
						EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
						return 1;
					}
					if (_wcsicmp(szFileName_APS, szFileName_cor) == 0) {
						MessageBoxW(hdwnd, L"Выходные файлы не должны совпадать.", L"Предупреждение", MB_OK | MB_ICONWARNING);
						continue;
					}
					if (!PathEndsWith(szFileName_APS, L"_screen_fint")) {
						MessageBoxW(hdwnd, L"Имя фазового экрана должно оканчиваться на _screen_fint.", L"Предупреждение", MB_OK | MB_ICONWARNING);
						continue;
					}
					if (_wcsicmp(szFileName_APS, szFileName_int) == 0 || _wcsicmp(szFileName_APS, szFileName_DEM) == 0) {
						MessageBoxW(hdwnd, L"Выходной файл не должен совпадать с входным.", L"Предупреждение", MB_OK | MB_ICONWARNING);
						continue;
					}
					break;
				}
				if (!PathEndsWith(szFileName_cor, L"_corr_fint")) {
					MessageBoxW(hdwnd, L"Имя корректированной интерферограммы должно оканчиваться на _corr_fint.", L"Предупреждение", MB_OK | MB_ICONWARNING);
					EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
					EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
					return 1;
				}
				
				// ��� 3: ��������� ������� ����������� ������ ������� � ������ �������� ������
				// ��������� ��������-���
				if (hwndPB) {
					SendMessage(hwndPB, PBM_SETPOS, 10, 0);
				}
				
				// ========================================================================
				// ����� ��� �������������� ������ � �������������� temp, pres, humi
				// ========================================================================
				// ����� ���������� ��������� ������ � ����������� ���������
				// ��������� temp, pres, humi ���������� � ������� ���������
				// � ����� ���� ������������ ��� ������� �������� � �������������� ������
				// ========================================================================
				
				//    ��������� ��������� ����� (��������������� -> ���������������� ���������������)
				if (hwndPB) {
					SendMessage(hwndPB, PBM_SETPOS, 25, 0);
				}
				{
					static TropoThreadParams tp;
					tp.hDlg = hdwnd;
					tp.intPath = szFileName_int;
					tp.demPath = szFileName_DEM;
					tp.corPath = szFileName_cor;
					tp.apsPath = szFileName_APS;
					tp.t1 = temp_int; tp.p1 = pres_int; tp.h1 = humi_int;
					tp.t2 = temp_dem; tp.p2 = pres_dem; tp.h2 = humi_dem;
					tp.angle = viewAngle;

					SetTropoProgressCallback([](int percent, void* ctx) {
						HWND h = (HWND)ctx;
						if (h && IsWindow(h)) {
							int mapped = 25 + (percent * 75 / 100);
							if (mapped > 100) mapped = 100;
							PostMessageW(h, WM_TROPO_PROGRESS, (WPARAM)mapped, 0);
						}
					}, hdwnd);

					s_processingInProgress = true;
					HANDLE hThread = CreateThread(NULL, 0, TropoThreadProc, &tp, 0, NULL);
					if (hThread) {
						CloseHandle(hThread);
					} else {
						s_processingInProgress = false;
						SetTropoProgressCallback(NULL, NULL);
						MessageBoxW(hdwnd, L"Не удалось запустить поток обработки.", L"Ошибка", MB_OK | MB_ICONERROR);
						EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
						EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
						if (hwndPB) SendMessage(hwndPB, PBM_SETPOS, 0, 0);
						return 1;
					}
				}
				return 1;
		   }
		break;

	case WM_TROPO_PROGRESS:
		if (hwndPB) {
			SendMessage(hwndPB, PBM_SETPOS, (WPARAM)wParam, 0);
		}
		return 1;

	case WM_TROPO_DONE: {
		s_processingInProgress = false;
		BOOL success1 = (wParam != 0);
		EnableWindow(GetDlgItem(hdwnd, ID_START), TRUE);
		EnableWindow(GetDlgItem(hdwnd, IDCANCEL), TRUE);
		if (success1) {
			if (hwndPB) SendMessage(hwndPB, PBM_SETPOS, 100, 0);
			MessageBoxW(hdwnd, L"Обработка успешно завершена!\nМожно выбрать новые выходные файлы и запустить обработку снова.", L"Готово", MB_OK | MB_ICONINFORMATION);
			if (hwndPB) SendMessage(hwndPB, PBM_SETPOS, 0, 0);
		} else {
			std::wstring err = GetLastTropoError();
			if (err.empty()) err = L"Ошибка при тропосферной коррекции!";
			MessageBoxW(hdwnd, err.c_str(), L"Ошибка", MB_OK | MB_ICONERROR);
			if (hwndPB) SendMessage(hwndPB, PBM_SETPOS, 0, 0);
		}
		return 1;
	}

	default:
		return 0;
	}
return 0;
}
