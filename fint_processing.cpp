// Тропосферная коррекция для Sentinel-1: *_fint (complex float) + *_srdem (float, м).
#include "fint_processor.h"
#include <cstdint>
#include <stdint.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <iostream>
#include <fstream>
#include <limits>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <cctype>
#include <sstream>
#include <iomanip>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#endif

// Длина волны Sentinel-1 (C-band), м
static constexpr double SENTINEL1_WAVELENGTH_M = 0.055465763412073;

static std::wstring g_lastTropoError;
static TropoProgressFn g_tropoProgressCallback = nullptr;
static void* g_tropoProgressCtx = nullptr;

static void setLastTropoError(const std::wstring& msg) { g_lastTropoError = msg; }
static void clearLastTropoError() { g_lastTropoError.clear(); }

std::wstring getLastTropoError() { return g_lastTropoError; }

void setTropoProgressCallback(TropoProgressFn fn, void* ctx) {
    g_tropoProgressCallback = fn;
    g_tropoProgressCtx = ctx;
}

static void appLog(const std::string& msg) {
    std::string path = "Sentinel1.log";
#ifdef _WIN32
    wchar_t exePath[MAX_PATH] = L"";
    if (GetModuleFileNameW(NULL, exePath, MAX_PATH) > 0) {
        std::wstring wp(exePath);
        const size_t lastSlash = wp.find_last_of(L"\\/");
        if (lastSlash != std::wstring::npos) {
            wp.resize(lastSlash + 1);
            wp += L"Sentinel1.log";
            const int len = WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), (int)wp.size(), NULL, 0, NULL, NULL);
            if (len > 0) {
                path.resize(static_cast<size_t>(len));
                WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), (int)wp.size(), &path[0], len, NULL, NULL);
            }
        }
    }
#endif
    std::ofstream f(path, std::ios::app);
    if (f.is_open()) {
        const time_t now = time(NULL);
        struct tm tmbuf = {};
#ifdef _WIN32
        if (localtime_s(&tmbuf, &now) == 0) {
#else
        if (localtime_r(&now, &tmbuf) != nullptr) {
#endif
            char tmb[32];
            if (strftime(tmb, sizeof(tmb), "%Y-%m-%d %H:%M:%S ", &tmbuf) > 0) {
                f << tmb;
            }
        }
        f << msg;
    }
}

#define LOG_ERR(x) do { std::ostringstream _log_oss; _log_oss << x << "\n"; appLog(_log_oss.str()); } while(0)

static std::string WideToUtf8(const std::wstring& src) {
    if (src.empty()) return {};
#ifdef _WIN32
    const int len = WideCharToMultiByte(CP_UTF8, 0, src.c_str(), (int)src.size(), NULL, 0, NULL, NULL);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, src.c_str(), (int)src.size(), &out[0], len, NULL, NULL);
    return out;
#else
    return std::string(src.begin(), src.end());
#endif
}

static bool pathEndsWith(const std::wstring& path, const wchar_t* suffix) {
    if (!suffix) return false;
    const size_t slen = wcslen(suffix);
    if (path.size() < slen) return false;
    return _wcsicmp(path.c_str() + path.size() - slen, suffix) == 0;
}

bool PathEndsWithFintSuffix(const wchar_t* path) {
    return path && pathEndsWith(std::wstring(path), L"_fint");
}

bool PathEndsWithSrdemSuffix(const wchar_t* path) {
    return path && pathEndsWith(std::wstring(path), L"_srdem");
}

bool BuildSrdemPathFromFint(const wchar_t* fintPath, wchar_t* srdemPath, size_t srdemPathCount) {
    if (!fintPath || !srdemPath || srdemPathCount == 0) return false;
    if (!PathEndsWithFintSuffix(fintPath)) return false;
    const std::wstring in(fintPath);
    if (in.size() < 5) return false;
    const std::wstring dem = in.substr(0, in.size() - 5) + L"_srdem";
    if (dem.size() + 1 > srdemPathCount) return false;
    wcscpy_s(srdemPath, srdemPathCount, dem.c_str());
    return true;
}

static std::wstring hdrPathForFint(const std::wstring& fintPath) {
    return fintPath + L".hdr";
}

static bool parseHdrDimensions(const std::wstring& hdrPath, uint32_t& samples, uint32_t& lines) {
    samples = 0;
    lines = 0;
    std::ifstream in(WideToUtf8(hdrPath), std::ios::binary);
    if (!in.is_open()) {
        setLastTropoError(L"Не найден или не открывается файл .hdr: " + hdrPath);
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
                line.pop_back();
            }
        }
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        auto trim = [](std::string& s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        };
        trim(key);
        trim(val);
        if (key.empty() || val.empty()) continue;
        for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        try {
            const unsigned long n = std::stoul(val);
            if (key == "samples") samples = static_cast<uint32_t>(n);
            if (key == "lines") lines = static_cast<uint32_t>(n);
        } catch (...) {
            continue;
        }
    }
    if (samples == 0 || lines == 0) {
        setLastTropoError(L"В .hdr должны быть строки samples = <число> и lines = <число>.");
        return false;
    }
    if (samples > 200000u || lines > 200000u) {
        setLastTropoError(L"Слишком большие размеры в .hdr.");
        return false;
    }
    return true;
}

static bool copyHdrFile(const std::wstring& srcHdr, const std::wstring& dstHdr) {
#ifdef _WIN32
    if (!CopyFileW(srcHdr.c_str(), dstHdr.c_str(), FALSE)) {
        setLastTropoError(L"Не удалось скопировать .hdr: " + dstHdr);
        return false;
    }
    return true;
#else
    std::ifstream in(WideToUtf8(srcHdr), std::ios::binary);
    std::ofstream out(WideToUtf8(dstHdr), std::ios::binary | std::ios::trunc);
    if (!in.is_open() || !out.is_open()) {
        setLastTropoError(L"Не удалось скопировать .hdr: " + dstHdr);
        return false;
    }
    out << in.rdbuf();
    return out.good();
#endif
}

bool GetFintDimensions(const wchar_t* fintPath, uint32_t& outWidth, uint32_t& outHeight) {
    if (!fintPath || !PathEndsWithFintSuffix(fintPath)) return false;
    return parseHdrDimensions(hdrPathForFint(fintPath), outWidth, outHeight);
}

bool BuildFintOutputPaths(const wchar_t* fintPath,
                          wchar_t* correctedPath,
                          size_t correctedPathCount,
                          wchar_t* screenPath,
                          size_t screenPathCount) {
    if (!fintPath || !correctedPath || !screenPath || correctedPathCount == 0 || screenPathCount == 0) {
        return false;
    }
    if (!PathEndsWithFintSuffix(fintPath)) return false;
    const std::wstring in(fintPath);
    if (in.size() < 5) return false;
    const std::wstring base = in.substr(0, in.size() - 5); // убрать "_fint"
    const std::wstring cor = base + L"_corr_fint";
    const std::wstring scr = base + L"_screen_fint";
    if (cor.size() + 1 > correctedPathCount || scr.size() + 1 > screenPathCount) return false;
    wcscpy_s(correctedPath, correctedPathCount, cor.c_str());
    wcscpy_s(screenPath, screenPathCount, scr.c_str());
    return true;
}

static void cleanupPartialOutput(const std::wstring& p1, const std::wstring& p2) {
    DeleteFileW(p1.c_str());
    DeleteFileW((p1 + L".hdr").c_str());
    DeleteFileW(p2.c_str());
    DeleteFileW((p2 + L".hdr").c_str());
}

static bool checkFileSizeAtLeast(const std::wstring& path, uint64_t minBytes) {
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    ULARGE_INTEGER sz;
    sz.LowPart = fad.nFileSizeLow;
    sz.HighPart = fad.nFileSizeHigh;
    return sz.QuadPart >= minBytes;
}

static std::vector<double> computeDh12Profile(int hmax,
                                              double tsc1, double ps1, double relHum1,
                                              double tsc2, double ps2, double relHum2,
                                              double incDeg,
                                              double& outLambda) {
    const double pi = 3.1415926536;
    const double Lapse = 0.0065;
    const double M = 0.029;
    const double R0 = 8.31;
    const double T0 = 288.0;
    const double ga = 9.8;
    outLambda = SENTINEL1_WAVELENGTH_M;

    const double inc = incDeg / 180.0 * pi;
    const double cosInc = std::cos(inc);
    if (!std::isfinite(cosInc) || std::abs(cosInc) < 1e-6) {
        setLastTropoError(L"Некорректный угол обзора.");
        return {};
    }
    if (!std::isfinite(ps1) || !std::isfinite(ps2) || ps1 <= 0.0 || ps2 <= 0.0) {
        setLastTropoError(L"Некорректное давление.");
        return {};
    }
    if (relHum1 < 0.0 || relHum1 > 100.0 || relHum2 < 0.0 || relHum2 > 100.0) {
        setLastTropoError(L"Влажность должна быть 0..100 %.");
        return {};
    }

    const double Ts1 = tsc1 + 273.15;
    const double Ps1 = ps1 * 1.33322;
    const double es1 = (1.0016 + 3.15 / 1000000.0 * ps1 - 0.0074 / ps1)
        * (6.112 * exp(17.62 * tsc1 / (243.12 + tsc1))) * relHum1 / 100.0;

    const double Ts2 = tsc2 + 273.15;
    const double Ps2 = ps2 * 1.33322;
    const double es2 = (1.0016 + 3.15 / 1000000.0 * ps2 - 0.0074 / ps2)
        * (6.112 * exp(17.62 * tsc2 / (243.12 + tsc2))) * relHum2 / 100.0;

    std::vector<double> dhd1(static_cast<size_t>(hmax) + 1, 0.0);
    std::vector<double> dhw1(static_cast<size_t>(hmax) + 1, 0.0);
    std::vector<double> dhd2(static_cast<size_t>(hmax) + 1, 0.0);
    std::vector<double> dhw2(static_cast<size_t>(hmax) + 1, 0.0);
    std::vector<double> dh12(static_cast<size_t>(hmax) + 1, 0.0);

    for (int i = 0; i < hmax; ++i) {
        dhd1[static_cast<size_t>(i)] = Ps1 * exp(-ga * M * i / (R0 * T0)) / (Ts1 - Lapse * i) * 7.76 / 100000.0 / cosInc;
        dhw1[static_cast<size_t>(i)] = es1 * pow((1.0 - Lapse * i / Ts1), M * ga / R0 / T0) / pow((Ts1 - Lapse * i), 2.0) * 3.73 / 10.0 / cosInc;
        dhd2[static_cast<size_t>(i)] = Ps2 * exp(-ga * M * i / (R0 * T0)) / (Ts2 - Lapse * i) * 7.76 / 100000.0 / cosInc;
        dhw2[static_cast<size_t>(i)] = es2 * pow((1.0 - Lapse * i / Ts2), M * ga / R0 / T0) / pow((Ts2 - Lapse * i), 2.0) * 3.73 / 10.0 / cosInc;
    }

    dh12[static_cast<size_t>(hmax)] = dhd1[static_cast<size_t>(hmax)] + dhw1[static_cast<size_t>(hmax)]
        - dhd2[static_cast<size_t>(hmax)] - dhw2[static_cast<size_t>(hmax)];
    for (int i = hmax - 1; i >= 0; --i) {
        dh12[static_cast<size_t>(i)] = dh12[static_cast<size_t>(i + 1)] + dhd1[static_cast<size_t>(i)] + dhw1[static_cast<size_t>(i)]
            - dhd2[static_cast<size_t>(i)] - dhw2[static_cast<size_t>(i)];
    }
    return dh12;
}

static std::vector<double> computeDh12WithDefaults(double tempDay1, double presDay1, double humiDay1,
                                                   double tempDay2, double presDay2, double humiDay2,
                                                   double viewAngle, double& lambdaOut) {
    return computeDh12Profile(7000, tempDay1, presDay1, humiDay1,
                              tempDay2, presDay2, humiDay2, viewAngle, lambdaOut);
}

static void applyTropoToComplexLine(float* data,
                                    float* screenLine,
                                    uint32_t width,
                                    const float* demLine,
                                    const std::vector<double>& dh12,
                                    double lambda,
                                    int hmax,
                                    double pi) {
    for (uint32_t col = 0; col < width; ++col) {
        const double demVal = static_cast<double>(demLine[col]);
        int itp = static_cast<int>(demVal);
        if (itp < 0) itp = 0;
        if (itp > hmax) itp = hmax;

        const double phase = -dh12[static_cast<size_t>(itp)] / lambda * 4.0 * pi;

        double tpre = static_cast<double>(data[col * 2 + 0]);
        double tpim = static_cast<double>(data[col * 2 + 1]);
        const double c = std::cos(phase);
        const double s = std::sin(phase);
        const double tprec = tpre * c + tpim * s;
        const double tpimc = tpim * c - tpre * s;

        data[col * 2 + 0] = static_cast<float>(tprec);
        data[col * 2 + 1] = static_cast<float>(tpimc);
        screenLine[col * 2 + 0] = static_cast<float>(c);
        screenLine[col * 2 + 1] = static_cast<float>(s);
    }
}

bool processTropoScreenFint(const std::wstring& interferogramPath,
                              const std::wstring& demPath,
                              const std::wstring& outputCorrectedPath,
                              const std::wstring& outputPhaseScreenPath,
                              double tempDay1, double presDay1, double humiDay1,
                              double tempDay2, double presDay2, double humiDay2,
                              double viewAngle) {
    clearLastTropoError();

    if (!PathEndsWithFintSuffix(interferogramPath.c_str())) {
        setLastTropoError(L"Интерферограмма должна иметь имя, оканчивающееся на _fint (без расширения).");
        return false;
    }
    if (!pathEndsWith(outputCorrectedPath, L"_corr_fint") ||
        !pathEndsWith(outputPhaseScreenPath, L"_screen_fint")) {
        setLastTropoError(L"Выходные файлы должны оканчиваться на _corr_fint и _screen_fint.");
        return false;
    }
    if (!PathEndsWithSrdemSuffix(demPath.c_str())) {
        setLastTropoError(L"ЦМР должна иметь имя, оканчивающееся на _srdem (без расширения).");
        return false;
    }
    {
        wchar_t expectedDem[_MAX_PATH] = L"";
        if (!BuildSrdemPathFromFint(interferogramPath.c_str(), expectedDem, _MAX_PATH) ||
            _wcsicmp(expectedDem, demPath.c_str()) != 0) {
            setLastTropoError(L"Путь к ЦМР не соответствует интерферограмме (ожидается то же имя с _srdem).");
            return false;
        }
    }

    uint32_t width = 0;
    uint32_t height = 0;
    const std::wstring hdrIn = hdrPathForFint(interferogramPath);
    if (!parseHdrDimensions(hdrIn, width, height)) {
        return false;
    }

    const uint64_t rowFloats = static_cast<uint64_t>(width) * 2u;
    const uint64_t rowDemFloats = static_cast<uint64_t>(width);
    const uint64_t intExpectedBytes = rowFloats * static_cast<uint64_t>(height) * sizeof(float);
    const uint64_t demExpectedBytes = rowDemFloats * static_cast<uint64_t>(height) * sizeof(float);
    if (intExpectedBytes == 0 || intExpectedBytes > 16ull * 1024 * 1024 * 1024) {
        setLastTropoError(L"Некорректный размер растра по .hdr.");
        return false;
    }

    if (!checkFileSizeAtLeast(interferogramPath, intExpectedBytes)) {
        setLastTropoError(L"Не найден файл интерферограммы или его размер меньше samples*lines*2*sizeof(float).");
        return false;
    }
    if (!checkFileSizeAtLeast(demPath, demExpectedBytes)) {
        setLastTropoError(L"Не найден файл ЦМР (_srdem) или его размер меньше samples*lines*sizeof(float).");
        return false;
    }

    std::ifstream fin(WideToUtf8(interferogramPath), std::ios::binary);
    std::ifstream fdem(WideToUtf8(demPath), std::ios::binary);
    if (!fin.is_open()) {
        setLastTropoError(L"Не удалось открыть интерферограмму для чтения.");
        return false;
    }
    if (!fdem.is_open()) {
        setLastTropoError(L"Не удалось открыть ЦМР (_srdem) для чтения.");
        fin.close();
        return false;
    }
    std::ofstream fCorr(WideToUtf8(outputCorrectedPath), std::ios::binary | std::ios::trunc);
    std::ofstream fScr(WideToUtf8(outputPhaseScreenPath), std::ios::binary | std::ios::trunc);
    if (!fCorr.is_open() || !fScr.is_open()) {
        setLastTropoError(L"Не удалось создать выходные файлы.");
        fin.close();
        fdem.close();
        cleanupPartialOutput(outputCorrectedPath, outputPhaseScreenPath);
        return false;
    }
    const std::wstring hdrSrc = hdrPathForFint(interferogramPath);
    if (!copyHdrFile(hdrSrc, hdrPathForFint(outputCorrectedPath)) ||
        !copyHdrFile(hdrSrc, hdrPathForFint(outputPhaseScreenPath))) {
        fin.close();
        fdem.close();
        fCorr.close();
        fScr.close();
        cleanupPartialOutput(outputCorrectedPath, outputPhaseScreenPath);
        return false;
    }

    double lambda = SENTINEL1_WAVELENGTH_M;
    std::vector<double> dh12 = computeDh12WithDefaults(tempDay1, presDay1, humiDay1,
                                                       tempDay2, presDay2, humiDay2,
                                                       viewAngle, lambda);
    if (dh12.empty() || !std::isfinite(lambda) || lambda <= 0.0) {
        fin.close();
        fdem.close();
        fCorr.close();
        fScr.close();
        cleanupPartialOutput(outputCorrectedPath, outputPhaseScreenPath);
        return false;
    }

    const int hmax = 7000;
    const double pi = 3.1415926536;
    std::vector<float> demLine(static_cast<size_t>(rowDemFloats));
    std::vector<float> intLine(static_cast<size_t>(rowFloats));
    std::vector<float> corrLine(static_cast<size_t>(rowFloats));
    std::vector<float> scrLine(static_cast<size_t>(rowFloats));

    const uint32_t progressStep = (height > 0) ? (height / 25u + 1u) : 1u;
    for (uint32_t row = 0; row < height; ++row) {
        if (g_tropoProgressCallback && (row % progressStep == 0 || row == height - 1)) {
            const int pct = static_cast<int>((row + 1) * 100 / height);
            g_tropoProgressCallback(pct, g_tropoProgressCtx);
        }

        fin.read(reinterpret_cast<char*>(intLine.data()), static_cast<std::streamsize>(rowFloats * sizeof(float)));
        if (!fin) {
            setLastTropoError(L"Ошибка чтения строки интерферограммы.");
            fin.close();
            fdem.close();
            fCorr.close();
            fScr.close();
            cleanupPartialOutput(outputCorrectedPath, outputPhaseScreenPath);
            return false;
        }
        fdem.read(reinterpret_cast<char*>(demLine.data()), static_cast<std::streamsize>(rowDemFloats * sizeof(float)));
        if (!fdem) {
            setLastTropoError(L"Ошибка чтения строки ЦМР (_srdem).");
            fin.close();
            fdem.close();
            fCorr.close();
            fScr.close();
            cleanupPartialOutput(outputCorrectedPath, outputPhaseScreenPath);
            return false;
        }

        corrLine = intLine;
        applyTropoToComplexLine(corrLine.data(), scrLine.data(), width,
                                demLine.data(), dh12, lambda, hmax, pi);

        fCorr.write(reinterpret_cast<const char*>(corrLine.data()), static_cast<std::streamsize>(rowFloats * sizeof(float)));
        fScr.write(reinterpret_cast<const char*>(scrLine.data()), static_cast<std::streamsize>(rowFloats * sizeof(float)));
        if (!fCorr || !fScr) {
            setLastTropoError(L"Ошибка записи выходных данных.");
            fin.close();
            fdem.close();
            fCorr.close();
            fScr.close();
            cleanupPartialOutput(outputCorrectedPath, outputPhaseScreenPath);
            return false;
        }
    }

    fin.close();
    fdem.close();
    fCorr.close();
    fScr.close();

    {
        std::ostringstream oss;
        oss << "[Sentinel1] lambda=" << lambda << " m, size=" << width << "x" << height << "\n";
        appLog(oss.str());
    }
    return true;
}

bool runTropoSelfTestsForApp(std::wstring& outError) {
    outError.clear();
    double lambda = 0.0;
    const std::vector<double> dh12 = computeDh12WithDefaults(12.2, 754.0, 96.0,
                                                             14.8, 757.0, 33.0,
                                                             40.0, lambda);
    if (dh12.size() != 7001) {
        outError = L"Self-test: dh12 size mismatch.";
        return false;
    }
    if (std::abs(lambda - SENTINEL1_WAVELENGTH_M) > 1e-12) {
        outError = L"Self-test: Sentinel-1 wavelength mismatch.";
        return false;
    }
    if (!BuildFintOutputPaths(L"C:\\data\\foo_fint", nullptr, 0, nullptr, 0)) {
        // expected false for null buffers
    }
    wchar_t cor[_MAX_PATH] = L"";
    wchar_t scr[_MAX_PATH] = L"";
    if (!BuildFintOutputPaths(L"C:\\data\\foo_fint", cor, _MAX_PATH, scr, _MAX_PATH)) {
        outError = L"Self-test: BuildFintOutputPaths failed.";
        return false;
    }
    if (wcscmp(cor, L"C:\\data\\foo_corr_fint") != 0 || wcscmp(scr, L"C:\\data\\foo_screen_fint") != 0) {
        outError = L"Self-test: output path naming mismatch.";
        return false;
    }
    wchar_t dem[_MAX_PATH] = L"";
    if (!BuildSrdemPathFromFint(L"C:\\data\\foo_fint", dem, _MAX_PATH) ||
        wcscmp(dem, L"C:\\data\\foo_srdem") != 0) {
        outError = L"Self-test: srdem path naming mismatch.";
        return false;
    }
    return true;
}
