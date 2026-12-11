/*
** $Id: lua_vm.h $
** Lua virtual machine
** See Copyright Notice in lua.h
*/

#ifndef lua_vm_h
#define lua_vm_h


#include "lua_state.h"

LUAI_FUNC void lua_vm_execute (lua_State *L, CallInfo *ci);

#endif
