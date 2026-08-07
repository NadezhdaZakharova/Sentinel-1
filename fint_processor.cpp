#include "fint_processor.h"

bool processTropoScreenFint(const std::wstring& interferogramPath,
                              const std::wstring& demPath,
                              const std::wstring& outputCorrectedPath,
                              const std::wstring& outputPhaseScreenPath,
                              double tempDay1, double presDay1, double humiDay1,
                              double tempDay2, double presDay2, double humiDay2,
                              double viewAngle);

std::wstring getLastTropoError();
void setTropoProgressCallback(TropoProgressFn fn, void* ctx);
bool runTropoSelfTestsForApp(std::wstring& outError);

#include "fint_processing.cpp"

bool ProcessTropoScreen(const wchar_t* interferogramPath,
                        const wchar_t* demPath,
                        const wchar_t* outputCorrectedPath,
                        const wchar_t* outputPhaseScreenPath,
                        double tempDay1, double presDay1, double humiDay1,
                        double tempDay2, double presDay2, double humiDay2,
                        double viewAngle) {
    if (!interferogramPath || !demPath || !outputCorrectedPath || !outputPhaseScreenPath) {
        return false;
    }
    return processTropoScreenFint(std::wstring(interferogramPath),
                                  std::wstring(demPath),
                                  std::wstring(outputCorrectedPath),
                                  std::wstring(outputPhaseScreenPath),
                                  tempDay1, presDay1, humiDay1,
                                  tempDay2, presDay2, humiDay2,
                                  viewAngle);
}

std::wstring GetLastTropoError() {
    return getLastTropoError();
}

bool RunTropoSelfTests(std::wstring& outError) {
    return runTropoSelfTestsForApp(outError);
}

void SetTropoProgressCallback(TropoProgressFn fn, void* ctx) {
    setTropoProgressCallback(fn, ctx);
}
