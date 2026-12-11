/*
** $Id: lua_zio.h $
** Buffered streams
** See Copyright Notice in lua.h
*/


#ifndef lua_zio_h
#define lua_zio_h

#include "lua.h"

#include "lua_mem.h"


#define EOZ	(-1)			/* end of stream */

typedef struct Zio ZIO;

#define zgetc(z)  (((z)->n--)>0 ?  cast_uchar(*(z)->p++) : lua_zio_fill(z))


typedef struct Mbuffer {
  char *buffer;
  size_t n;
  size_t buffsize;
} Mbuffer;

#define lua_zio_initbuffer(L, buff) ((buff)->buffer = NULL, (buff)->buffsize = 0)

#define lua_zio_buffer(buff)	((buff)->buffer)
#define lua_zio_sizebuffer(buff)	((buff)->buffsize)
#define lua_zio_bufflen(buff)	((buff)->n)

#define lua_zio_buffremove(buff,i)	((buff)->n -= cast_sizet(i))
#define lua_zio_resetbuffer(buff) ((buff)->n = 0)


#define lua_zio_resizebuffer(L, buff, size) \
	((buff)->buffer = lua_mem_reallocvchar(L, (buff)->buffer, \
				(buff)->buffsize, size), \
	(buff)->buffsize = size)

#define lua_zio_freebuffer(L, buff)	lua_zio_resizebuffer(L, buff, 0)


LUAI_FUNC void lua_zio_init (lua_State *L, ZIO *z, lua_Reader reader,
                                        void *data);


/* --------- Private Part ------------------ */

struct Zio {
  size_t n;			/* bytes still unread */
  const char *p;		/* current position in buffer */
  lua_Reader reader;		/* reader function */
  void *data;			/* additional data */
  lua_State *L;			/* Lua state (for reader) */
};


LUAI_FUNC int lua_zio_fill (ZIO *z);

#endif
