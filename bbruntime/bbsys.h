#ifndef BBSYS_H
#define BBSYS_H

#include "basic.h"
#include "../sdlruntime/sdlruntime.h"

#include <string>
#include <utility>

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
	std::string message;
	const char* err;
	bbEx(const char* e) : message(e ? e : ""), err(e ? message.c_str() : nullptr) {}
	bbEx(const bbEx& o) : message(o.message), err(o.err ? message.c_str() : nullptr) {}
	bbEx(bbEx&& o) noexcept : message(std::move(o.message)), err(o.err ? message.c_str() : nullptr) {}
	bbEx& operator=(const bbEx& o) {
		message = o.message;
		err = o.err ? message.c_str() : nullptr;
		return *this;
	}
	bbEx& operator=(bbEx&& o) noexcept {
		message = std::move(o.message);
		err = o.err ? message.c_str() : nullptr;
		return *this;
	}
};

#define RTEX( _X_ ) throw bbEx( _X_ );

#endif