//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Shared-library symbol visibility macro for the FluxRTC public C++20 API.
//
#pragma once

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(FLUX_STATIC)
#    define FLUX_API
#  elif defined(FLUX_EXPORTS)
#    define FLUX_API __declspec(dllexport)
#  else
#    define FLUX_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  if defined(FLUX_STATIC)
#    define FLUX_API
#  else
#    define FLUX_API __attribute__((visibility("default")))
#  endif
#else
#  define FLUX_API
#endif
