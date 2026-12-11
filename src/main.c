#include "api/api.h"
#include "core/os.h"
#include "util.h"
#include "boot.lua.h"
#include <lualib.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>

void safely_print_lua_stack(lua_State* L) {
  printf("Lua Stack:\n");
  lua_Debug ar;
  int level = 0;
  while (lua_getstack(L, level, &ar) && level <= 32) {
    lua_getinfo(L, "nSl", &ar);
    printf("  %s:%d in %s\n",
      ar.short_src,
      ar.currentline,
      ar.name ? ar.name : "<anonymous>"
    );
    level++;
  }
}

static lua_State* LastLuaCtx;
#ifdef WIN32
#include <windows.h>

const char* get_exception_name(ULONG32 code) {
  switch(code) {
  case EXCEPTION_ACCESS_VIOLATION: return "EXCEPTION_ACCESS_VIOLATION";
  case EXCEPTION_INT_DIVIDE_BY_ZERO: return "EXCEPTION_INT_DIVIDE_BY_ZERO";
  case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
  case EXCEPTION_ILLEGAL_INSTRUCTION: return "EXCEPTION_ILLEGAL_INSTRUCTION";
  case EXCEPTION_STACK_OVERFLOW: return "EXCEPTION_STACK_OVERFLOW";
  default: return "UNKNOWN_EXCEPTION";
  }
}

static int win_crash_handler(EXCEPTION_POINTERS* ep) {
  if (!ep || !ep->ExceptionRecord) {
    return EXCEPTION_CONTINUE_SEARCH;
  }

  unsigned long code = ep->ExceptionRecord->ExceptionCode;
  switch (code) {
  case EXCEPTION_ACCESS_VIOLATION:
  case EXCEPTION_INT_DIVIDE_BY_ZERO:
  case EXCEPTION_FLT_DIVIDE_BY_ZERO:
  case EXCEPTION_ILLEGAL_INSTRUCTION:
  case EXCEPTION_STACK_OVERFLOW:
    break;
  default:
    return EXCEPTION_CONTINUE_SEARCH;
  }

  printf("\r\n========== LUA NATIVE CRASH ==========\n");
  printf("Exception: 0X%08lX %s\n", code, get_exception_name(code));
  printf("Exception Addr: %p\n", ep->ExceptionRecord->ExceptionAddress);
  safely_print_lua_stack(LastLuaCtx);
  fflush(stdout);

  // let the system auto process expection(generate a dump file acording to system settings)
  return EXCEPTION_CONTINUE_SEARCH;
}
#endif

bool step(void* arg) {
  lua_State* T = arg;
  LastLuaCtx = T;

  if (luax_resume(T, 0) == LUA_YIELD) {
    return true;
  }

  if (lua_type(T, 1) == LUA_TSTRING && !strcmp(lua_tostring(T, 1), "restart")) {
    return false;
  } else {
    int status = lua_tointeger(T, 1);
    lovrSetLogCallback(NULL, NULL);
    luax_close(T);
    os_destroy();
    exit(status);
    return false;
  }
}

int main(int argc, char** argv) {
  os_init();

  AddVectoredExceptionHandler(1, win_crash_handler);

  for (;;) {
    lua_State* L = luaL_newstate();
    luax_setmainthread(L);
    luaL_openlibs(L);
    luax_preload(L);

    lua_newtable(L);
    static Variant cookie;
    luax_pushvariant(L, &cookie);
    lua_setfield(L, -2, "restart");
    for (int i = 0; i < argc; i++) {
      lua_pushstring(L, argv[i]);
      lua_rawseti(L, -2, i);
    }
    lua_setglobal(L, "arg");

    lua_pushcfunction(L, luax_getstack);
    int status = luax_loadbufferx(L, (const char*) etc_boot_lua, etc_boot_lua_len, "@boot.lua", NULL);
    if (status != 0 || lua_pcall(L, 0, 1, -2)) {
      fprintf(stderr, "%s\n", lua_tostring(L, -1));
      os_destroy();
      return 1;
    }

    lua_State* T = lua_tothread(L, -1);
    lovrSetLogCallback(luax_vlog, T);

#ifdef EMSCRIPTEN
    os_set_emscripten_loop(step, T);
    return 0;
#else
    for (;;) {
      if (step(T)) {
        os_sleep(0.);
      } else {
        luax_checkvariant(T, 2, &cookie);
        if (cookie.type == TYPE_OBJECT) memset(&cookie, 0, sizeof(cookie));
        lovrSetLogCallback(NULL, NULL);
        luax_close(L);
        break;
      }
    }
#endif
  }
}
