//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUX_CONFIG_OS_H_
#define INCLUDE_FLUX_CONFIG_OS_H_

#if _WIN32
	#define 	Flux_OS_WIN       1
#else
	#define 	Flux_OS_WIN       0
#endif

#ifdef __ANDROID__
	#define 	Flux_OS_ANDROID     1
#else
	#define 	Flux_OS_ANDROID     0
#endif

#ifdef __APPLE__
	#include <TargetConditionals.h>
	#if TARGET_OS_IPHONE
	#define 	Flux_OS_MAC       0
	#define 	Flux_OS_IOS       1
	#elif TARGET_OS_OSX
	#define 	Flux_OS_MAC       1
	#define 	Flux_OS_IOS       0
	#endif
	#define Flux_OS_APPLE         1
#else
	#define     Flux_OS_APPLE     0
	#define 	Flux_OS_MAC       0
	#define 	Flux_OS_IOS       0
#endif

#if defined(__linux__) && !Flux_OS_ANDROID
	#define 	Flux_OS_LINUX     1
#else
	#define 	Flux_OS_LINUX     0
#endif

#define Flux_OS_RTOS 0

#endif /* INCLUDE_FLUX_CONFIG_OS_H_ */
