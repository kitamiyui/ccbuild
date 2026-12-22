/* ====================================================================
   $File:     ccb.c      $
   $Date:     2026-12-16 $
   $Revision: 2026-12-21 $
   $Creator:  I Am a Cat $
   ==================================================================== */

// TODO: Incremental build (recompile only changed sources).
// TODO: Debug / Release build configurations.

#if defined(_WIN32)

#include <windows.h>
#include <process.h>
#include <errno.h>

#elif defined(__linux__)

#define _POSIX_C_SOURCE 200809L

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <dirent.h>

#else
#error Unsupported platform
#endif

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

typedef int8_t    s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;
typedef uint8_t   u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef float    f32;
typedef double   f64;
typedef s32      b32;

#define global_variable static
#define local_persist static

// ====================================================================
// $ Macros $
// ====================================================================

#define ASSERT(expr, message)				\
  do {							\
    if (!(expr)) {					\
      fprintf(stderr, "[ERROR] %s() at %s:%d: %s\n",	\
              __func__, __FILE__, __LINE__, message);	\
      abort();						\
    }							\
  } while (0)
  
#define ADD_OPTIONS(cmd, ...)				\
  do {							\
    const char *args[] = {__VA_ARGS__, NULL};	        \
    for (int i = 0; args[i]; i++) {			\
      SL_append(cmd, args[i]);				\
    }							\
  } while (0)

#define ADD_LIBRARIES(lib, ...)				\
  do {							\
    const char *args[] = {__VA_ARGS__, NULL};	        \
    for (int i = 0; args[i]; i++) {			\
      SL_append(lib, args[i]);				\
    }							\
  } while (0)

// ====================================================================
// $ Structures $
// ====================================================================

// NOTE: capacity, size (Byte)
typedef struct {
  u8    *buffer;
  size_t capacity;
  size_t offset;
} Arena;

typedef struct {
  char **items;
  size_t count;
  size_t count_max;
} String_list;

// ====================================================================
// $ Global Variables $
// ====================================================================

typedef enum { MODE_C = 0, MODE_CPP = 1 } Build_mode;

global_variable Arena global_arena = {0};
global_variable Build_mode global_build_mode = 0;
global_variable String_list self_rebuild_option = {0};
global_variable b32 self_updated = 0;

// ====================================================================
// $ Memory Management $
// ====================================================================

b32 arena_init(Arena *arena, size_t capacity) {
  arena->buffer = malloc(capacity);
  
  if (!arena->buffer)
    return 0;
  
  arena->capacity = capacity;
  arena->offset = 0;
  return 1;
}

#define DEFAULT_ALIGN 16

void *arena_alloc(Arena *arena, size_t size) {
  if (size > SIZE_MAX - (DEFAULT_ALIGN - 1))
    return NULL;
  
  size = (size + DEFAULT_ALIGN - 1) & ~(DEFAULT_ALIGN - 1);
  
  if (arena->offset > arena->capacity)
    return NULL;
  if (size > arena->capacity - arena->offset)
    return NULL;
  
  void *ptr = arena->buffer + arena->offset;
  arena->offset += size;
  return ptr;
}

void arena_reset(Arena *arena) {
  arena->offset = 0;
}

void arena_free(Arena *arena) {
  free(arena->buffer);
  *arena = (Arena){0};
}

// ====================================================================
// $ String List Functions $
// ====================================================================

// NOTE: "SL" stands for "String List"
void SL_append(String_list *sl, const char *str) {
  if (sl->count >= sl->count_max) {
    size_t count_max_new = 0;
    char **new_items = NULL;
    
    ASSERT(sl->count_max <= SIZE_MAX / 2,
	   "count_max overflow!");
    
    count_max_new = sl->count_max ? sl->count_max * 2 : 8;
    
    ASSERT(count_max_new <= SIZE_MAX / sizeof(*sl->items),
	   "count_max overflow!");
    
    new_items = arena_alloc(
			    &global_arena,
			    count_max_new * sizeof(*new_items)
			   );

    ASSERT(new_items, "arena_alloc failed!");
    
    if (sl->count) {
      memcpy(
	     new_items,
	     sl->items,
	     sl->count * sizeof(*new_items)
	    );
    }
    
    sl->items = new_items;
    sl->count_max = count_max_new;
  }

  // NOTE: "NULL" should only be available for building functions!
  if (str == NULL) {
    sl->items[sl->count++] = NULL;
    return;
  }
  
  char *copy = arena_alloc(&global_arena, strlen(str) + 1);
  ASSERT(copy != NULL, "arena_alloc failed!");
  
  strcpy(copy, str);
  sl->items[sl->count++] = copy;
}

void SL_merge(String_list *pre_sl, String_list *new_sl) {
  for (size_t i = 0; i < new_sl->count; i++) {
    SL_append(pre_sl, new_sl->items[i]);
  }
}

// ====================================================================
// $ Process Management $
// ====================================================================

b32 CMD(char *const args[]) {

#if defined(_WIN32)
  
  intptr_t status = _spawnvp(
			     _P_WAIT,
			     args[0],
			     (const char *const *)args
			     );
  if (status == -1) {
    perror("_spawnvp");
    exit(EXIT_FAILURE);
  }

  return status == 0;
  
#elif defined(__linux__)

  // NOTE: Execute a command. args must end with NULL.
  pid_t pid = fork();
  if (pid < 0) {
    perror("fork");
    exit(EXIT_FAILURE);
  }
  if (pid == 0) {
    execvp(args[0], args);
    perror("execvp");
    _exit(127);
  }
  int status;
  if (waitpid(pid, &status, 0) < 0) {
    perror("waitpid");
    exit(EXIT_FAILURE);
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    fprintf(stderr, "Command failed: %s\n", args[0]);
    exit(EXIT_FAILURE);
  }

  // TODO: Return status

#endif
  
}

void self_restart(void) {

#if defined(_WIN32)

  char *args[] = {"_ccb.exe", "1", NULL};
  
  intptr_t status = _spawnvp(
			     _P_NOWAIT,
			     "_ccb.exe",
			     (const char *const *)args
			     );
  if (status == -1) {
    perror("_spawnvp");
    exit(EXIT_FAILURE);
  }

  exit(EXIT_SUCCESS);
  
#elif defined(__linux__)

  // TODO ...
  
#endif
  
}

// ====================================================================
// $ File Management $
// ====================================================================

#if defined(__linux__)

typedef DIR Directory;
typedef struct dirent Directory_entry;
typedef struct stat Status;

#define MAX_PATH 1024

#endif

b32 has_extension(const char *name, const char *extension) {
  size_t name_length = strlen(name);
  size_t extension_length = strlen(extension);

  return name_length >= extension_length &&
    strcmp(name + name_length - extension_length, extension) == 0;
}

b32 has_file(const char *directory, const char *file_name) {
  b32 found = 0;
  
#if defined(_WIN32)

  // NOTE: MAX_PATH has been defined in "windows.h"
  char search_path[MAX_PATH];
  int n = snprintf(
		   search_path,
		   sizeof(search_path),
		   "%s\\*",
		   directory
		   );
  ASSERT(n >= 0 && (size_t)n < sizeof(search_path), "Path too long!");
  
  WIN32_FIND_DATAA entry;
  HANDLE dir = FindFirstFileA(search_path, &entry);

  ASSERT(dir != INVALID_HANDLE_VALUE, "Find first file failed!");

  do {
    char *name = entry.cFileName;
    if (strcmp(name, file_name) == 0) found = 1;
  } while (FindNextFileA(dir, &entry));

  ASSERT(FindClose(dir), "Find close failed!");
  
#elif defined(__linux__)

  // TODO ...
  
#endif

  return found;
}

#define MAX_RECURSION 8

String_list find_source(const char *directory, u8 recursion) {
  String_list src = {0};

#if defined(_WIN32)

  char search_path[MAX_PATH];
  int n = snprintf(
		   search_path,
		   sizeof(search_path),
		   "%s\\*",
		   directory
		   );

  ASSERT(n >= 0 && (size_t)n < sizeof(search_path), "Path too long!");
  
  WIN32_FIND_DATAA entry;
  HANDLE dir = FindFirstFileA(search_path, &entry);

  ASSERT(dir != INVALID_HANDLE_VALUE, "Find first file failed!");

  do {
    char *name = entry.cFileName;

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
      continue;
    if (strcmp(name, "ccb.c") == 0)
      continue;

    char path[MAX_PATH];
    n = snprintf(path, sizeof(path), "%s/%s", directory, name);
    ASSERT(n >= 0 && (size_t)n < sizeof(path), "Path too long!");

    if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      if (recursion > 0) {
	String_list tmp = find_source(path, recursion - 1);
	SL_merge(&src, &tmp);
      }
    } else {
      switch (global_build_mode) {
      case MODE_C:
	if (has_extension(name, ".c")) SL_append(&src, path);
	break;
      case MODE_CPP:
	if (has_extension(name, ".cpp")) SL_append(&src, path);
	break;
      default:
	ASSERT(0, "Unsupported build mode!");
      }
    }    
  } while (FindNextFileA(dir, &entry));

  ASSERT(FindClose(dir), "Find close failed!");

#elif defined(__linux__)
  
  Directory *dir = opendir(directory);
  ASSERT(dir != NULL, "opendir failed!");
  Directory_entry *entry;
  Status status;

  // NOTE: Walk directories, "readdir()" is an iterator.
  while ((entry = readdir(dir)) != NULL) {
    char *name = entry->d_name;
    
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
      continue;
    if (strcmp(name, "ccb.c") == 0 )
      continue;
    
    char path[MAX_PATH];
    int n = snprintf(path, sizeof(path), "%s/%s", directory, name);
    
    ASSERT(n >= 0 && (size_t)n < sizeof(path), "Path too long!");
    ASSERT(stat(path, &status) == 0, "stat failed!");
    
    if (S_ISDIR(status.st_mode)) {
      
      if (recursion > 0) {
	String_list tmp_src = find_source(path, recursion - 1);
	SL_merge(&src, &tmp_src);
      }
      
    } else if (S_ISREG(status.st_mode)) {
      switch (global_build_mode) {
      case MODE_C: {
	if (has_extension(name, ".c")) SL_append(&src, path);
      } break;
      case MODE_CPP: {
	if (has_extension(name, ".cpp")) SL_append(&src, path);
      } break;
      default: {
	ASSERT(0, "Unsupported build mode!");
      } break;
      }
    }
  }
  
  ASSERT(closedir(dir) == 0, "closedir failed!");

#endif
  
  return src;
}

// ====================================================================
// $ Building Procedure $
// ====================================================================

#if defined(_WIN32)

#define OBJ_EXT ".obj"
#define STATIC_LIB_EXT ".lib"
#define DYNAMIC_LIB_EXT ".dll"
#define EXE_EXT ".exe"

#elif defined(__linux__)

#define OBJ_EXT ".o"
#define STATIC_LIB_EXT ".a"
#define DYNAMIC_LIB_EXT ".so"
#define EXE_EXT ""

#endif

// NOTE: args must end with NULL!
void select_compiler(String_list *cmd) {
  switch (global_build_mode) {
  case MODE_C: {
    SL_append(cmd, "gcc");
  } break;
  case MODE_CPP: {
    SL_append(cmd, "g++");
  } break;
  default: {
    ASSERT(0, "Unsupported build mode!");
  } break;
  }
}

String_list build_object(String_list opt, String_list src) {
  String_list obj = {0};

  for (size_t i = 0; i < src.count; i++) {
    size_t src_path_len = strlen(src.items[i]);
    size_t path_size = src_path_len + strlen(OBJ_EXT) + 1;
    char *out = arena_alloc(&global_arena, path_size);
    ASSERT(out != NULL, "arena_alloc failed!");

    int base_len = 0;
    switch (global_build_mode) {
    case MODE_C: {
      base_len = (int)(src_path_len - 2);
    } break;
    case MODE_CPP: {
      base_len = (int)(src_path_len - 4);
    } break;
    default: {
      ASSERT(0, "Unsupported build mode!");
    } break;
    }
    snprintf(
	     out,
	     path_size,
	     "%.*s" OBJ_EXT,
	     base_len,
	     src.items[i]
	    );
    SL_append(&obj, out);
    
    String_list cmd = {0};

    select_compiler(&cmd);
    
    SL_merge(&cmd, &opt);
    SL_append(&cmd, "-c");
    SL_append(&cmd, src.items[i]);
    SL_append(&cmd, "-o");
    SL_append(&cmd, out);
    SL_append(&cmd, NULL);

    CMD(cmd.items);
  }

  return obj;
}

void build_static_library(String_list obj, const char *out) {
    String_list cmd = {0};

    SL_append(&cmd, "ar");
    SL_append(&cmd, "rcs");
    SL_append(&cmd, out);

    SL_merge(&cmd, &obj);
    SL_append(&cmd, NULL);

    CMD(cmd.items);
}

void build_dynamic_library(String_list obj, const char *out) {
    String_list cmd = {0};

    select_compiler(&cmd);
    
    SL_append(&cmd, "-shared");
    SL_merge(&cmd, &obj);
    
    SL_append(&cmd, "-o");
    SL_append(&cmd, out);
    SL_append(&cmd, NULL);

    CMD(cmd.items);
}

void build_executable(String_list opt,
		      String_list obj,
		      String_list lib,
		      const char *out) {
  String_list cmd = {0};

  select_compiler(&cmd);
  
  SL_merge(&cmd, &opt);
  SL_merge(&cmd, &obj);
  SL_merge(&cmd, &lib);
  
  SL_append(&cmd, "-o");
  SL_append(&cmd, out);
  SL_append(&cmd, NULL);
  
  CMD(cmd.items);
}

void build_common(String_list opt,
		  String_list src,
		  String_list lib,
		  const char *out) {
  String_list final = {0};

  select_compiler(&final);
  
  SL_merge(&final, &opt);
  SL_merge(&final, &src);
  SL_merge(&final, &lib);
  
  SL_append(&final, "-o");
  SL_append(&final, out);
  SL_append(&final, NULL);
  
  CMD(final.items);
}

void self_rebuild(void) {
  String_list cmd = {0};
  
  SL_append(&cmd, "gcc");
  SL_merge(&cmd, &self_rebuild_option);
  SL_append(&cmd, "ccb.c");
  SL_append(&cmd, "-o");

#if defined(_WIN32)
  
  SL_append(&cmd, "_ccb.exe");
  
#elif defined(__linux__)

  // TODO ...
  
#endif
  
  SL_append(&cmd, NULL);
  
  if (!CMD(cmd.items)) {
    fprintf(stderr, "Self rebuild failed!\n");
    return;
  }
  self_restart();
}

// ====================================================================
// $ Program Entry $
// ====================================================================

int main(int argc, char **argv) {

  self_updated = (argc > 1);
  
  b32 arena_init_status = arena_init(&global_arena, 1024 * 1024);
  ASSERT(arena_init_status, "arena_init failed!");

  // Self-rebuilding:
  ADD_OPTIONS(
	      &self_rebuild_option,
	      "-std=c11"
	      // "-Wall",
	      // "-Wextra"
	      );
  
  if (!self_updated) {
    self_rebuild();
  } else {

#if defined(_WIN32)
    
    if (remove("ccb.exe") != 0) {
      perror("remove ccb.exe");
      exit(EXIT_FAILURE);
    }
    if (rename("_ccb.exe", "ccb.exe") != 0) {
      perror("rename _ccb.exe");
      exit(EXIT_FAILURE);
    }

#elif defined(__linux__)

    // TODO ...

#endif
    
  }
  
  // ==================================================================
  // Set up building here!!
  // ==================================================================

  global_build_mode = MODE_C;

  String_list dll_src = find_source("src", MAX_RECURSION);
  String_list app_src = find_source("app", MAX_RECURSION);
  String_list dll_opt = {0};
  String_list app_opt = {0};
  String_list app_lib = {0};

  ADD_OPTIONS(&dll_opt,
	      "-Wall", "-Wextra", "-O2",
	      "-Iinclude",
	      "-DMATHKIT_BUILD");
  ADD_OPTIONS(&app_opt,
	      "-Wall", "-Wextra", "-O2",
	      "-Iinclude");

  String_list dll_obj = build_object(dll_opt, dll_src);
  build_dynamic_library(dll_obj, "bin/mathkit.dll");

  ADD_OPTIONS(&app_lib,
	      "-Lbin", "-lmathkit");
  build_common(app_opt, app_src, app_lib, "bin/test_app.exe");
  
  // ==================================================================
  // The end!!
  // ==================================================================
  
  arena_free(&global_arena);
  
  return 0;
}
