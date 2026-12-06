/* miniz (MIT, see LICENSE) for the remote mode of MicronSDR: only the inflate of the WebSocket
   compression (permessage-deflate) of micron-server; no file and no archive functions */
#define MINIZ_NO_STDIO
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz.c"
