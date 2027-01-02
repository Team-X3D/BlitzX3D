#include "std.h"
#include "bbsys.h"
#include "bbruntime.h"
#ifdef USING_ANGELSCRIPT
#include "bbangel.h"
#endif
#include "../sdlruntime/sdlutf8.h"
#include "../MultiLang/MultiLang.h"
#include "../debugger/debugger.h"
#include <codecvt>
#include <cstdlib>

std::string* ErrorMessagePool::memoryAccessViolation = 0;
int ErrorMessagePool::size = 0;
bool ErrorMessagePool::hasMacro = false;

void bbEnd() {
    sdl_runtime->debugInfo(MultiLang::program_ended);
    RTEX(0);
}

void bbStop() {
    sdl_runtime->debugStop();
    if (!sdl_runtime->idle()) RTEX(0);
}

void bbDisableClose() {
    HMENU hmenu = GetSystemMenu(sdl_runtime->hwnd, false);
    RemoveMenu(hmenu, SC_CLOSE, MF_BYCOMMAND);
}

void bbAppTitle(BBStr* ti, BBStr* cp) {
    sdl_runtime->setTitle(*ti, *cp);
    delete ti; delete cp;
}

void bbRuntimeError(BBStr* str) {
    std::string t = *str; delete str;
    if (t.size() > 255) t[255] = 0;
    static char err[256];
    strcpy(err, t.c_str());
    RTEX(UTF8::convertToAnsi(err).c_str());
}

void bbMemoryAccessViolation() {
    extern void throw_mav();
    throw_mav();
}

void bbInitErrorMsgs(int number, bool hasMacro) {
    delete[] ErrorMessagePool::memoryAccessViolation;
    ErrorMessagePool::memoryAccessViolation = new std::string[number];
    ErrorMessagePool::size = number;
    ErrorMessagePool::hasMacro = hasMacro;
}

void bbSetErrorMsg(int pos, BBStr* str) {
    if (ErrorMessagePool::memoryAccessViolation != 0 && pos < ErrorMessagePool::size) {
        ErrorMessagePool::memoryAccessViolation[pos] = str->c_str();
    }
    delete str;
}

BBStr* bbGetException() {
    std::string base = std::format("{0}: {1}", errorfunc, errorlog);
    std::string full = bbReleaseCrashReport(base.c_str());
    return new BBStr(full);
}

void bbClearException() {
    errorfunc = "";
    errorlog = "";
}

typedef void (*BBExceptionHandler)(BBStr* message);
static BBExceptionHandler appExceptionHandler = nullptr;

void bbSetExceptionHandler(void* handler) {
    appExceptionHandler = reinterpret_cast<BBExceptionHandler>(handler);
}

void bbClearExceptionHandler() {
    appExceptionHandler = nullptr;
}

bool bbCallExceptionHandler(const char* message) {
    if (!appExceptionHandler) return false;
    appExceptionHandler(new BBStr(message ? message : ""));
    return true;
}

BBStr* bbGetUserLanguage() {
    wchar_t buf[6]; // should enough
    GetUserDefaultLocaleName(buf, 6);
    return new BBStr(std::wstring_convert<std::codecvt_utf8<wchar_t>>().to_bytes(buf));
}

BBStr* bbGetLocaleInfo() {
    char szLangName[10];
    GetLocaleInfoA(GetSystemDefaultLCID(), LOCALE_SABBREVLANGNAME, szLangName, sizeof(szLangName) / sizeof(szLangName[0]));
    return new BBStr(szLangName);
}

int bbExecFile(BBStr* f) {
    std::string t = *f;
    delete f;
    int n = sdl_runtime->execute(t);
    if (!sdl_runtime->idle()) RTEX(0);
    return n;
}

int bbGetGraphicsLevel() {
    return 93;
}

void bbDelay(int ms) {
    if (!sdl_runtime->delay(ms)) RTEX(0);
}

void bbSleep(int millisecs) {
    ::Sleep(millisecs);
}

int bbDebuggerAttached() {
    return debug ? 1 : 0;
}

void bbExceptionDialog(int enable) {
}

int bbMilliSecs() {
    return sdl_runtime->getMilliSecs();
}

BBStr* bbCommandLine() {
    return new BBStr(sdl_runtime->commandLine());
}

BBStr* bbSystemProperty(BBStr* p) {
    std::string t = sdl_runtime->systemProperty(*p);
    delete p; return new BBStr(t);
}

BBStr* bbGetEnv(BBStr* env_var) {
    std::wstring name = UTF8::convertToUtf16(*env_var);
    delete env_var;

    size_t len = 0;
    _wgetenv_s(&len, nullptr, 0, name.c_str());
    if (!len) return new BBStr("");

    std::wstring value(len, L'\0');
    _wgetenv_s(&len, value.data(), len, name.c_str());
    if (len) value.resize(len - 1);
    return new BBStr(UTF8::convertToAnsi(value));
}

void bbSetEnv(BBStr* env_var, BBStr* val) {
    std::wstring name = UTF8::convertToUtf16(*env_var);
    std::wstring value = UTF8::convertToUtf16(*val);
    _wputenv_s(name.c_str(), value.c_str());
    delete env_var;
    delete val;
}

sdlTimer* bbCreateTimer(int hertz) {
    sdlTimer* t = sdl_runtime->createTimer(hertz);
    return t;
}

int bbWaitTimer(sdlTimer* t) {
    int n = t->wait();
    if (!sdl_runtime->idle()) RTEX(0);
    return n;
}

void bbFreeTimer(sdlTimer* t) {
    sdl_runtime->freeTimer(t);
}

std::string utf16_to_utf8(std::u16string&& utf16_string) {
    std::wstring_convert<std::codecvt_utf8_utf16<int16_t>, int16_t> convert;
    auto p = reinterpret_cast<const int16_t*>(utf16_string.data());
    return convert.to_bytes(p, p + utf16_string.size());
}

BBStr* bbGetClipboardContents() {
    OpenClipboard(nullptr);
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    BBStr* str;
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        char16_t* pszText = static_cast<char16_t*>(GlobalLock(data));
        std::u16string wtext(pszText);
        GlobalUnlock(data);
        str = new BBStr(utf16_to_utf8(std::move(wtext)));
    }
    else {
        str = new BBStr("");
    }
    CloseClipboard();
    return str;
}

void bbSetClipboardContents(BBStr* contents) {
    std::wstring chs = UTF8::convertToUtf16(contents->data());
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, (chs.size() + 1) * sizeof(wchar_t));
    memcpy(GlobalLock(hMem), chs.data(), (chs.size() + 1) * sizeof(wchar_t));
    GlobalUnlock(hMem);
    OpenClipboard(nullptr);
    EmptyClipboard();
    SetClipboardData(CF_UNICODETEXT, hMem);
    CloseClipboard();
}

void bbMessageBox(BBStr* title, BBStr* text) {
    MessageBoxW(sdl_runtime->hwnd, UTF8::convertToUtf16(text->c_str()).c_str(), UTF8::convertToUtf16(title->c_str()).c_str(), MB_APPLMODAL | MB_ICONINFORMATION);
    delete title; delete text;
}

void bbDebugLog(BBStr* t) {
    sdl_runtime->debugLog(t->c_str());
    delete t;
}

void bbDebugLogWarning(BBStr* t) {
    std::string msg = "[WARNING] " + *t;
    sdl_runtime->debugLog(msg.c_str());
    delete t;
}

void bbDebugLogError(BBStr* t) {
    std::string msg = "[ERROR] " + *t;
    sdl_runtime->debugLog(msg.c_str());
    delete t;
}

void _bbDebugStmt(int pos, const char* file) {
    static ULONGLONG lastMemStatTick = 0;
    ULONGLONG now = GetTickCount64();
    if (now - lastMemStatTick >= 50) {
        lastMemStatTick = now;
        extern BBMemStats bbGetMemStats();
        BBMemStats ms = bbGetMemStats();
        DbgSysMemStats sys;
        sys.tag = DBGSYS_MEMSTATS;
        sys.objCnt = ms.objCnt;
        sys.unrelObjCnt = ms.unrelObjCnt;
        sys.stringCnt = ms.stringCnt;
        sys.workingSetBytes = ms.workingSetBytes;
        sdl_runtime->debugSys(&sys);
    }

    _bbReleaseStmt(pos, file);

    if (sdl_runtime->debugStmt(pos, file)) {
        return;
    }

    if (!sdl_runtime->idle()) RTEX(0);
}

void _bbDebugEnter(void* frame, void* env, const char* func) {
    _bbReleaseEnter(func);
    sdl_runtime->debugEnter(frame, env, func);
}

void _bbDebugLeave() {
    _bbReleaseLeave();
    sdl_runtime->debugLeave();
}

bool basic_create();
bool basic_destroy();
void basic_link(void (*rtSym)(const char* sym, void* pc));
bool math_create();
bool math_destroy();
void math_link(void (*rtSym)(const char* sym, void* pc));
bool string_create();
bool string_destroy();
void string_link(void (*rtSym)(const char* sym, void* pc));
bool stream_create();
bool stream_destroy();
void stream_link(void (*rtSym)(const char* sym, void* pc));
bool sockets_create();
bool sockets_destroy();
void sockets_link(void (*rtSym)(const char* sym, void* pc));
bool net_create();
bool net_destroy();
void net_link(void (*rtSym)(const char* sym, void* pc));
#ifdef USING_RECAST
bool nav_create();
bool nav_destroy();
void nav_link(void (*rtSym)(const char* sym, void* pc));
#endif
bool filesystem_create();
bool filesystem_destroy();
void filesystem_link(void (*rtSym)(const char* sym, void* pc));
bool bank_create();
bool bank_destroy();
void bank_link(void (*rtSym)(const char* sym, void* pc));
bool graphics_create();
bool graphics_destroy();
void graphics_link(void (*rtSym)(const char* sym, void* pc));
bool input_create();
bool input_destroy();
void input_link(void (*rtSym)(const char* sym, void* pc));
bool audio_create();
bool audio_destroy();
void audio_link(void (*rtSym)(const char* sym, void* pc));

bool userlibs_create();
void userlibs_destroy();
void userlibs_link(void (*rtSym)(const char* sym, void* pc));

bool blitz3d_create();
bool blitz3d_destroy();
void blitz3d_link(void (*rtSym)(const char* sym, void* pc));

void bbruntime_link(void (*rtSym)(const char* sym, void* pc)) {

    rtSym("End", bbEnd);
    rtSym("Stop", bbStop);
    rtSym("AppTitle$title$close_prompt=\"\"", bbAppTitle);
    rtSym("RuntimeError$message", bbRuntimeError);
    rtSym("MemoryAccessViolation", bbMemoryAccessViolation);
    rtSym("InitErrorMsgs%number%hasMacro=0", bbInitErrorMsgs);
    rtSym("SetErrorMsg%pos$message", bbSetErrorMsg);
    rtSym("$GetException", bbGetException);
    rtSym("ClearException", bbClearException);
    rtSym("SetExceptionHandler%handler", bbSetExceptionHandler);
    rtSym("ClearExceptionHandler", bbClearExceptionHandler);
    rtSym("ExecFile$command", bbExecFile);
    rtSym("Delay%millisecs", bbDelay);
    rtSym("Sleep%millisecs", bbSleep);
    rtSym("%DebuggerAttached", bbDebuggerAttached);
    rtSym("ExceptionDialog%enable", bbExceptionDialog);
    rtSym("%MilliSecs", bbMilliSecs);
    rtSym("$CommandLine", bbCommandLine);
    rtSym("$SystemProperty$property", bbSystemProperty);
    rtSym("$GetEnv$env_var", bbGetEnv);
    rtSym("SetEnv$env_var$value", bbSetEnv);
    rtSym("DisableClose", bbDisableClose);
    rtSym("$GetUserLanguage", bbGetUserLanguage);
    rtSym("$GetLocaleInfo", bbGetLocaleInfo);

    rtSym("%CreateTimer%hertz", bbCreateTimer);
    rtSym("%WaitTimer%timer", bbWaitTimer);
    rtSym("FreeTimer%timer", bbFreeTimer);
    rtSym("$GetClipboardContents", bbGetClipboardContents);
    rtSym("SetClipboardContents$contents", bbSetClipboardContents);
    rtSym("MessageBox$title$text", bbMessageBox);
    rtSym("DebugLog$text", bbDebugLog);
    rtSym("DebugLogWarning$text", bbDebugLogWarning);
    rtSym("DebugLogError$text", bbDebugLogError);

    rtSym("_bbDebugStmt", _bbDebugStmt);
    rtSym("_bbDebugEnter", _bbDebugEnter);
    rtSym("_bbDebugLeave", _bbDebugLeave);
    rtSym("_bbReleaseEnter", _bbReleaseEnter);
    rtSym("_bbReleaseLeave", _bbReleaseLeave);
    rtSym("_bbReleaseStmt", _bbReleaseStmt);

    basic_link(rtSym);
    math_link(rtSym);
    string_link(rtSym);
    stream_link(rtSym);
    sockets_link(rtSym);
    net_link(rtSym);
#ifdef USING_RECAST
    nav_link(rtSym);
#endif
    filesystem_link(rtSym);
    bank_link(rtSym);
    graphics_link(rtSym);
    input_link(rtSym);
    audio_link(rtSym);
    blitz3d_link(rtSym);
    userlibs_link(rtSym);
#ifdef USING_ANGELSCRIPT
    angel_link(rtSym);
#endif
}

//start up error
static std::string startup_error_msg;
static void sue(const char* t) {
    startup_error_msg = std::format(MultiLang::startup_error, t);
}

bool bbruntime_create() {
    INIT(basic);
    INIT(math);
    INIT(string);
    INIT(stream);
    INIT(sockets);
    INIT(net);
#ifdef USING_RECAST
    INIT(nav);
#endif
    INIT(filesystem);
    INIT(bank);
    INIT(graphics);
    INIT(input);
    INIT(audio);
    INIT(blitz3d);
#ifdef USING_ANGELSCRIPT
    INIT(angel);
#endif
    return true;
}

bool bbruntime_destroy() {
#ifdef USING_ANGELSCRIPT
    angel_destroy();
#endif
    userlibs_destroy();
    blitz3d_destroy();
    audio_destroy();
    input_destroy();
    graphics_destroy();
    bank_destroy();
    filesystem_destroy();
    net_destroy();
#ifdef USING_RECAST
    nav_destroy();
#endif
    sockets_destroy();
    stream_destroy();
    string_destroy();
    math_destroy();
    basic_destroy();
    return true;
}

inline static const wchar_t* CharToWchar(const char* ch) {
    const size_t len = strlen(ch) + 1;
    wchar_t* wch = new wchar_t[len];
    mbstowcs(wch, ch, len);
    return wch;
}

inline const char* getCharPtr(std::string str) {
    char* cha = new char[str.size() + 1];
    memcpy(cha, str.c_str(), str.size() + 1);
    const char* p = cha;
    return p;
}

inline static unsigned long ExceptionFilter(PEXCEPTION_POINTERS ex, PEXCEPTION_POINTERS& pex) {
    if (
        ex->ExceptionRecord->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO ||
        ex->ExceptionRecord->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION ||
        ex->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW ||
        ex->ExceptionRecord->ExceptionCode == EXCEPTION_INT_OVERFLOW ||
        ex->ExceptionRecord->ExceptionCode == EXCEPTION_FLT_OVERFLOW ||
        ex->ExceptionRecord->ExceptionCode == EXCEPTION_FLT_DIVIDE_BY_ZERO ||
        ex->ExceptionRecord->ExceptionCode == 0xE0000001
        ) {
        pex = ex;
        return EXCEPTION_EXECUTE_HANDLER;
    } else if (ex->ExceptionRecord->ExceptionCode == 0xE0000002) {
        errorfunc = getCharPtr(reinterpret_cast<const char*>(ex->ExceptionRecord->ExceptionInformation[0]));
        errorlog = getCharPtr(reinterpret_cast<const char*>(ex->ExceptionRecord->ExceptionInformation[1]));
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

inline static void program(void (*pc)()) {
    PEXCEPTION_POINTERS ex = NULL;
    __try {
        if (!sdl_runtime->idle()) RTEX(0);
        pc();
        sdl_runtime->debugInfo(MultiLang::program_ended);
    }
    __except (ExceptionFilter(GetExceptionInformation(), ex)) {
        switch (ex->ExceptionRecord->ExceptionCode) {
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
            bbruntime_panic(MultiLang::integer_divide_zero);
            break;
        case EXCEPTION_ILLEGAL_INSTRUCTION:
            bbruntime_panic(MultiLang::illegal_instruction);
            break;
        case EXCEPTION_STACK_OVERFLOW:
            bbruntime_panic(MultiLang::stack_overflow);
            break;
        case EXCEPTION_INT_OVERFLOW:
            bbruntime_panic(MultiLang::integer_overflow);
            break;
        case EXCEPTION_FLT_OVERFLOW:
            bbruntime_panic(MultiLang::float_overflow);
            break;
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:
            bbruntime_panic(MultiLang::float_divide_zero);
            break;
        case 0xE0000001:
            bbruntime_panic(CharToWchar(reinterpret_cast<const char*>(ex->ExceptionRecord->ExceptionInformation[0])));
            break;
        }
    }
}

const char* bbruntime_run(sdlRuntime* rt, void (*pc)(), bool dbg) {
    debug = dbg;
    sdl_runtime = rt;
    bbReleaseReset();

    startup_error_msg.clear();
    if (!bbruntime_create()) {
        return getCharPtr(startup_error_msg.empty() ? MultiLang::unable_start_program : startup_error_msg.c_str());
    }
    const char* t = 0;
    try {
        program(pc);
    }
    catch (const bbEx& x) {
        t = x.err ? getCharPtr(x.err) : 0;
    }
    catch (const std::exception& e) {
        t = e.what() ? getCharPtr(e.what()) : MultiLang::unknown_exception_thrown;
    }
    catch (...) {
        t = MultiLang::unknown_exception_thrown;
    }
    bbruntime_destroy();
    return t;
}

void bbruntime_panic(const wchar_t* err) {
    std::wstring msg = err ? err : L"";
    std::wstring_convert<std::codecvt_utf8<wchar_t>> conv;
    if (bbCallExceptionHandler(conv.to_bytes(msg).c_str())) return;
    if (bbReleaseFile() || bbReleaseDepth() > 0) {
        const char* file = bbReleaseFile();
        if (file && file[0]) {
            int pos = bbReleasePos();
            int row = (pos >> 16) & 0xffff, col = pos & 0xffff;
            wchar_t loc[1024];
            size_t n = 0;
            mbstowcs_s(&n, loc, 1024, file, _TRUNCATE);
            msg += L"\r\n\r\nLocation: ";
            msg += loc;
            wchar_t rc[64];
            swprintf_s(rc, 64, L" (line %d, col %d)", row + 1, col + 1);
            msg += rc;
        }
        if (bbReleaseDepth() > 0) {
            msg += L"\r\n\r\nCall stack (innermost first):\r\n";
            for (int i = bbReleaseDepth() - 1; i >= 0; --i) {
                const char* f = bbReleaseFuncAt(i);
                if (!f || !f[0]) continue;
                wchar_t fn[256];
                size_t n = 0;
                mbstowcs_s(&n, fn, 256, f, _TRUNCATE);
                msg += L"  ";
                msg += fn;
                msg += L"\r\n";
            }
        }
    }
    MessageBoxW(sdl_runtime->hwnd, msg.c_str(), MultiLang::runtime_error, MB_APPLMODAL);
    ExitProcess(-1);
}