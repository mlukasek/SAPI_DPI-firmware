// A small HTTP/1.0 server for the web pages of the DPI (2026-10-16). lwIP raw API: the callbacks (lwIP
// background, core 0) only collect a request; web_poll() in the main loop hands a complete one to the handler and
// sends the answer piece by piece, without copying (the body stays where the handler put it until it is
// acknowledged). Up to WEB_CONNS connections, one dynamic answer at a time, "Connection: close".
// A long body (a file to download) comes from a read function piece by piece through a ring of WEB_STREAM_BUF
// bytes, one such stream at a time (2026-10-17).

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WEB_CONNS 4
#define WEB_REQ_MAX 2048        // request line, headers and body together
#define WEB_RESP_MAX 16384      // the buffer for dynamic answers
#define WEB_STREAM_BUF 8192     // the ring of a stream (a download)

typedef struct {
    char method[8];             // GET, POST
    char path[96];              // decoded, without the query
    char query[192];            // as it came ("cmd=disk&detail=1")
    char password[64];          // X-Password header
    bool x_dpi;                 // X-DPI header: only our page sends it (a page of another site can not)
    const char *body;           // POST body (not 0-terminated past body_len... it is: a 0 follows)
    size_t body_len;
} web_req_t;

typedef struct {
    int status;                 // 200, 401, 404 ...
    const char *type;           // "application/json", ...
    const void *body;           // flash or the buffer of the handler; stays valid until sent
    size_t len;
    bool gzip;                  // body is gzip (Content-Encoding)
    bool cache;                 // may be cached (static files)
    // a stream instead of body: len is the whole size; read gives the next bytes (main loop, may use the SD
    // card), the count or < 0 on an error; done comes once at the end, also when the client went away
    int (*read)(void *buf, uint32_t n);
    void (*done)(void);
    const char *filename;       // Content-Disposition: attachment (save as)
} web_resp_t;

// buf/size: WEB_RESP_MAX bytes for a dynamic body
typedef void (*web_handler_t)(const web_req_t *req, web_resp_t *resp, char *buf, size_t size);

bool web_init(uint16_t port, web_handler_t handler);   // false: no listen (or port 0)
void web_poll(void);                                    // main loop
uint16_t web_port(void);                                // 0 = off
bool web_streaming(void);                               // a stream (download) is running
bool web_query(const char *query, const char *key, char *out, size_t size);   // a decoded parameter
