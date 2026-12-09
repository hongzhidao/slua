/*
** $Id: lua_debug.h $
** Auxiliary functions from Debug Interface module
** See Copyright Notice in lua.h
*/

#ifndef lua_debug_h
#define lua_debug_h


#include "lua_state.h"


#define pcRel(pc, p)	(cast_int((pc) - (p)->code) - 1)


/* Active Lua function (given call info) */
#define ci_func(ci)		(clLvalue(s2v((ci)->func.p)))


#define resethookcount(L)	(L->hookcount = L->basehookcount)

/*
** mark for entries in 'lineinfo' array that has absolute information in
** 'abslineinfo' array
*/
#define ABSLINEINFO	(-0x80)


/*
** MAXimum number of successive Instructions WiTHout ABSolute line
** information. (A power of two allows fast divisions.)
*/
#if !defined(MAXIWTHABS)
#define MAXIWTHABS	128
#endif


LUAI_FUNC int lua_debug_getfuncline (const Proto *f, int pc);
LUAI_FUNC const char *lua_debug_findlocal (lua_State *L, CallInfo *ci, int n,
                                                    StkId *pos);
LUAI_FUNC l_noret lua_debug_typeerror (lua_State *L, const TValue *o,
                                                const char *opname);
LUAI_FUNC l_noret lua_debug_callerror (lua_State *L, const TValue *o);
LUAI_FUNC l_noret lua_debug_forerror (lua_State *L, const TValue *o,
                                               const char *what);
LUAI_FUNC l_noret lua_debug_concaterror (lua_State *L, const TValue *p1,
                                                  const TValue *p2);
LUAI_FUNC l_noret lua_debug_opinterror (lua_State *L, const TValue *p1,
                                                 const TValue *p2,
                                                 const char *msg);
LUAI_FUNC l_noret lua_debug_tointerror (lua_State *L, const TValue *p1,
                                                 const TValue *p2);
LUAI_FUNC l_noret lua_debug_ordererror (lua_State *L, const TValue *p1,
                                                 const TValue *p2);
LUAI_FUNC l_noret lua_debug_errnnil (lua_State *L, LClosure *cl, int k);
LUAI_FUNC l_noret lua_debug_runerror (lua_State *L, const char *fmt, ...);
LUAI_FUNC const char *lua_debug_addinfo (lua_State *L, const char *msg,
                                                  TString *src, int line);
LUAI_FUNC l_noret lua_debug_errormsg (lua_State *L);
LUAI_FUNC int lua_debug_traceexec (lua_State *L, const Instruction *pc);
LUAI_FUNC int lua_debug_tracecall (lua_State *L);


#endif
