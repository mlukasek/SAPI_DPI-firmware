// A small HTTP/1.0 server for the web pages of the DPI (2026-10-16). lwIP raw API: the callbacks (lwIP
// background, core 0) only collect a request; web_poll() in the main loop hands a complete one to the handler and
// sends the answer piece by piece, without copying (the body stays where the handler put it until it is
// acknowledged). Up to WEB_CONNS connections, one dynamic answer at a time, "Connection: close".
// A long body (a file to download) comes from a read function piece by piece through a ring of WEB_STREAM_BUF
// bytes, one such stream at a time (2026-10-17). The body of a PUT (a file to upload) goes the other way: the
// handler gets the headers only and accepts it with put/put_end; the bytes wait in a ring of WEB_UPLOAD_BUF and
// lwIP opens the TCP window again only for those put (written), so a slow SD card slows the sender down.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WEB_CONNS 4
#define WEB_REQ_MAX 2048        // request line, headers and body together
#define WEB_RESP_MAX 16384      // the buffer for dynamic answers
#define WEB_STREAM_BUF 8192     // the ring of a stream (a download)
#define WEB_UPLOAD_BUF 16384    // the ring of an upload: more than TCP_WND plus the first bytes after the headers

typedef struct {
    char method[8];             // GET, POST, PUT
    char path[96];              // decoded, without the query
    char query[512];            // as it came ("cmd=disk&detail=1"); a rename has two encoded paths
    char password[64];          // X-Password header (or Authorization: Bearer, for the MCP server)
    bool x_dpi;                 // X-DPI header: only our page sends it (a page of another site can not)
    bool json;                  // Content-Type: application/json (neither: a page of another site, unasked)
    const char *body;           // POST body (not 0-terminated past body_len... it is: a 0 follows)
    size_t body_len;
    bool upload;                // PUT: the body is not here, it comes to put (see web_resp_t)
    uint32_t content_length;
    bool has_length;            // Content-Length came (a chunked body has none: not supported)
} web_req_t;

typedef struct web_resp {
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
    // an upload (req->upload): the handler takes it by setting put, else its answer goes out at once. put gets
    // the body piece by piece (main loop, may use the SD card), 0 or < 0 on an error (the rest is then read and
    // dropped). put_end comes once: ok = all of the body was put; it fills the answer into resp (buf/size as for
    // the handler), resp is NULL when the client went away (only clean up)
    int (*put)(const void *buf, uint32_t n);
    void (*put_end)(bool ok, struct web_resp *resp, char *buf, size_t size);
    // an answer that is not ready yet (2026-10-21, the MCP tool cpm waits for SAPI): the handler sets later and
    // nothing else; web_poll calls it (main loop, buf/size as for the handler) until it returns true with the answer
    // in resp. resp NULL: the client went away, only clean up. One at a time (a second one is answered 503), at
    // most 30 s; the other requests go on meanwhile.
    bool (*later)(struct web_resp *resp, char *buf, size_t size);
} web_resp_t;

// buf/size: WEB_RESP_MAX bytes for a dynamic body
typedef void (*web_handler_t)(const web_req_t *req, web_resp_t *resp, char *buf, size_t size);

bool web_init(uint16_t port, web_handler_t handler);   // false: no listen (or port 0)
void web_poll(void);                                    // main loop
uint16_t web_port(void);                                // 0 = off
bool web_streaming(void);                               // a stream (download) is running
bool web_uploading(void);                               // an upload is running
bool web_query(const char *query, const char *key, char *out, size_t size);   // a decoded parameter

// A check of the whole transfer (2026-10-17): the CRC32 (as zip) of the body bytes the DPI sent or took. A stream
// has the header X-Stream: <id>; afterwards web_stream_crc(id) gives what was sent, the page compares it with what
// came. An upload: web_upload_crc() in put_end is the CRC32 of the bytes given to put, for the answer.
uint32_t web_crc32(uint32_t crc, const void *buf, size_t n);  // crc = 0 at the start
bool web_stream_crc(uint32_t id, uint32_t *bytes, uint32_t *crc, bool *complete);    // false: another stream
uint32_t web_upload_crc(void);
