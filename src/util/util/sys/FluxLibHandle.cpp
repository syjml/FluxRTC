//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxLibHandle.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxFile.h>

#include <cstdio>
#include <cstring>

#if Flux_OS_WIN
#include <windows.h>
#include <basetyps.h>
#include <minwindef.h>
#ifdef _MSC_VER
#include <direct.h>
#endif
#else
#include <dlfcn.h>
#endif

FluxLibHandle::~FluxLibHandle() {
	unloadObject();
}

FluxLibHandle::FluxLibHandle(FluxLibHandle&& other) noexcept : handle_(other.handle_) {
	other.handle_ = nullptr;
}

FluxLibHandle& FluxLibHandle::operator=(FluxLibHandle&& other) noexcept {
	if (this != &other) {
		unloadObject();
		handle_ = other.handle_;
		other.handle_ = nullptr;
	}
	return *this;
}

const char* FluxLibHandle::lastError() {
#if Flux_OS_WIN
	return "loadlib error";
#else
	const char* err = dlerror();
	return err ? err : "";
#endif
}

void* FluxLibHandle::loadSysObject(const char* sofile) {
	unloadObject();
#if Flux_OS_WIN
	handle_ = static_cast<void*>(LoadLibraryA(sofile));
#else
	handle_ = dlopen(sofile, RTLD_NOW | RTLD_LOCAL);
#endif
	if (handle_ == nullptr) {
		fluxrtc::log::error("Failed loading %s: %s", sofile, lastError());
	}
	return handle_;
}

void* FluxLibHandle::loadObject(const char* sofile) {
	unloadObject();
	char file1[250]{};
	char file_path_getcwd[200]{};
	if (fluxrtc::fs::getLibPath(file_path_getcwd, sizeof(file_path_getcwd)) != Flux_Ok) {
		fluxrtc::log::error("Failed loading shared obj %s: %s,getcwd error!", sofile, lastError());
		return nullptr;
	}

#if Flux_OS_WIN
	std::snprintf(file1, sizeof(file1), "%s/%s.dll", file_path_getcwd, sofile);
	handle_ = static_cast<void*>(LoadLibraryA(file1));
#else
	std::snprintf(file1, sizeof(file1), "%s/%s.so", file_path_getcwd, sofile);
	handle_ = dlopen(file1, RTLD_NOW | RTLD_LOCAL);
#endif

	if (handle_ == nullptr) {
		fluxrtc::log::error("Failed loading shared obj %s: %s", sofile, lastError());
	}
	return handle_;
}

void* FluxLibHandle::loadFunction(const char* name) {
	if (handle_ == nullptr) {
		return nullptr;
	}
#if Flux_OS_WIN
	void* symbol = reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle_), name));
#else
	void* symbol = dlsym(handle_, name);
#endif
	if (symbol == nullptr) {
		fluxrtc::log::error("Failed loading function %s: %s", name, lastError());
	}
	return symbol;
}

void FluxLibHandle::unloadObject() {
	if (handle_ != nullptr) {
#if Flux_OS_WIN
		FreeLibrary(static_cast<HMODULE>(handle_));
#else
		dlclose(handle_);
#endif
		handle_ = nullptr;
	}
}
