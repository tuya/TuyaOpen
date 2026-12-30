/**
 * @file tflite_compat_undef.h
 * @brief Undefine SDK memory macros that collide with TFLite C++ identifiers.
 *
 * @copyright Copyright (c) 2021-2026 Tuya Inc. All Rights Reserved.
 */

#ifndef __TFLITE_COMPAT_UNDEF_H__
#define __TFLITE_COMPAT_UNDEF_H__

/* Root CMakeLists force-includes tal_compat.h -> core_memory.h, which defines
 * Malloc/Calloc/Free function-like macros that clash with TFLite C++ methods.
 */
#ifdef Free
#undef Free
#endif

#ifdef Malloc
#undef Malloc
#endif

#ifdef Calloc
#undef Calloc
#endif

#endif /* __TFLITE_COMPAT_UNDEF_H__ */
