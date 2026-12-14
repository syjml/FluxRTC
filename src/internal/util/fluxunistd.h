//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef INCLUDE_FLUXUTIL_FLUXUNISTD_H_
#define INCLUDE_FLUXUTIL_FLUXUNISTD_H_

#include <internal/flux_config.h>

#ifdef _MSC_VER
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#define flux_usleep(x) Sleep(x>1000?x/1000:1)
//void flux_usleep(int ns){
 //       Sleep(ns>1000?ns/1000:1);
//}
#define flux_sleep(x) Sleep(1000*x)
#else


#include <unistd.h>
#define flux_usleep usleep
#define flux_sleep sleep
#define flux_exit exit
#endif


#endif /* INCLUDE_FLUXUTIL_FLUXUNISTD_H_ */
