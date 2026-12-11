#pragma once

#if defined(TE_PROFILE_ENABLED)

// TracyOpenGL.hpp calls GL by name, so glad must come first.
#include <glad/gl.h>
#include <tracy/TracyOpenGL.hpp>

#define TE_PROFILER_GPU_CONTEXT() TracyGpuContext
#define TE_PROFILER_GPU_COLLECT() TracyGpuCollect

#else

#define TE_PROFILER_GPU_CONTEXT() ((void)0)
#define TE_PROFILER_GPU_COLLECT() ((void)0)

#endif
