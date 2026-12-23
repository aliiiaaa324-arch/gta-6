// How the Metal renderer has the iPhone's app make a shader that the title uses and that is not made yet (ios/ShaderMaker).
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// `status`: "ok"; "stopped", after which another try can help; else why it cannot be made. `line` belongs to the index and `row` to the
// Metal texts' manifest (ios/ShaderMaker/ShaderMaker.h).
typedef void (*gta6rt_shader_made)(void* to, const char* status, const char* line, const char* row, const char* error);
// Makes shader `name` and calls answer(to, ...) before it returns.
typedef void (*gta6rt_shader_make)(void* context, const char* name, gta6rt_shader_made answer, void* to);

#ifdef __cplusplus
}
#endif
