// Shared-library visibility and static-consumer linkage.
#pragma once

#if defined(_WIN32)
#  if defined(SEQUEL_BUILDING_DLL)
#    define SEQUEL_API __declspec(dllexport)
#  elif defined(SEQUEL_STATIC)
#    define SEQUEL_API
#  else
#    define SEQUEL_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define SEQUEL_API __attribute__((visibility("default")))
#else
#  define SEQUEL_API
#endif

