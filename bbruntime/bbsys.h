#ifndef BBSYS_H
#define BBSYS_H

#include "basic.h"
#include "../sdlruntime/sdlruntime.h"

#include <string>

extern bool debug;
extern sdlRuntime* sdl_runtime;
extern const char* errorfunc;
extern const char* errorlog;

#ifdef USING_ANGELSCRIPT
bool angel_is_executing();
#endif

void _bbReleaseEnter(const char* func);
void _bbReleaseLeave();
void _bbReleaseStmt(int pos, const char* file);
void bbReleaseReset();
std::string bbReleaseCrashReport(const char* msg);
int bbReleaseDepth();
const char* bbReleaseFuncAt(int depthIndex);
int bbReleasePos();
const char* bbReleaseFile();

struct bbEx {
	const char* err;
	bbEx(const char* e) : err(e) {
#ifdef USING_ANGELSCRIPT
		if (e && !angel_is_executing()) sdl_runtime->debugError(e);
#else
		if (e) sdl_runtime->debugError(e);
#endif
	}
};

#define RTEX( _X_ ) throw bbEx( _X_ );

#endif