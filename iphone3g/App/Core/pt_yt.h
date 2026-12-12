/*
 * pt_yt.h -- resolves a YouTube video for playback on the phone: the visitor id and the
 * InnerTube player response of the ANDROID_VR client (docs/PLAN.md, "Playback"). Pure C99 over
 * pt_http and pt_json. The caller owns the pt_http_client (one per thread).
 *
 * Why ANDROID_VR: its formats carry plain URLs (no signature cipher, no n-challenge), and itag
 * 18 (H.264 Baseline 640x360 with AAC-LC, MP4, progressive) is among them. A googlevideo URL is
 * bound to the IP that asked for it, so the phone resolves it and downloads it itself.
 */
#ifndef PT_YT_H
#define PT_YT_H

#include <stddef.h>
#include <stdint.h>

#include "pt_http.h"

enum pt_yt_err {
    PT_YT_OK = 0,
    PT_YT_E_PARAM,      /* bad video id or argument */
    PT_YT_E_NOMEM,
    PT_YT_E_NETWORK,    /* transport failure: info->http_err holds the pt_http_err */
    PT_YT_E_HTTP,       /* a non-200 answer: info->http_status */
    PT_YT_E_PROTO       /* the answer is not the JSON we expect */
};

typedef struct pt_yt_options {
    const char *android_vr_version;  /* clientVersion of ANDROID_VR, digits and dots; NULL or invalid = 1.65.10 */
    const char *language;            /* hl, e.g. "ja"; NULL = "ja" */
    const char *region;              /* gl, e.g. "JP"; NULL = "JP" */
    int timeout_ms;                  /* per socket operation; <= 0 = 20 s */
} pt_yt_options;

typedef struct pt_yt_format {
    int itag;
    int width;               /* 0 if absent */
    int height;              /* 0 if absent */
    long bitrate;            /* bits per second, 0 if absent */
    int64_t content_length;  /* bytes, 0 if absent */
    char *mime;              /* e.g. video/mp4; codecs="avc1.42001E, mp4a.40.2" (may be NULL) */
    char *url;               /* plain URL; NULL when the format is only offered with a cipher */
    char *cipher;            /* signatureCipher (or cipher) text: s, sp, url; NULL for a plain URL (pt_sig.h) */
    char *quality;           /* qualityLabel, e.g. "360p" (may be NULL) */
} pt_yt_format;

/*
 * What the WEB_EMBEDDED_PLAYER request needs, as the server (api.cgi/ejs/player?v=) gives it: the
 * embed page's context object, the visitor it names, and the player's values. All strings are
 * NUL-terminated and kept by the caller during the call.
 */
typedef struct pt_yt_web_context {
    const char *context;          /* the context object (a JSON object, as text): client, thirdParty, ... */
    const char *visitor;          /* client.visitorData, sent as X-Goog-Visitor-Id */
    const char *client_version;   /* client.clientVersion, digits and dots */
    const char *user_agent;       /* client.userAgent, sent as User-Agent */
    const char *flags;            /* encryptedHostFlags of the embedded player (NULL or "" to omit) */
    long signature_timestamp;     /* the player's signatureTimestamp (8-digit form, e.g. 20795001) */
} pt_yt_web_context;

typedef struct pt_yt_info {
    char *visitor;           /* the visitor id that was used: cache it for about 14 days */
    char *status;            /* playabilityStatus.status: "OK", "LOGIN_REQUIRED", "UNPLAYABLE", ... */
    char *reason;            /* playabilityStatus.reason (may be NULL) */
    char *title;             /* videoDetails.title (may be NULL) */
    char *author;            /* videoDetails.author (may be NULL) */
    double length_seconds;   /* videoDetails.lengthSeconds, 0 if absent */
    int is_live;             /* videoDetails.isLive */
    pt_yt_format *formats;   /* streamingData.formats, then adaptiveFormats */
    size_t n_formats;
    int http_status;         /* status of the last player request (0 if no answer came) */
    int http_err;            /* pt_http_err of the last request that failed in transport */
} pt_yt_info;

/* The visitor id for the VISIONOS identity. On success *out is a malloc'd string (free it). */
int pt_yt_fetch_visitor(pt_http_client *c, const pt_yt_options *opt, char **out);

/*
 * The player response of one video (an 11-character id). visitor: a cached visitor id, or NULL
 * or "" to fetch one. When the answer is LOGIN_REQUIRED the visitor is renewed once and the
 * request is repeated. PT_YT_OK means an answer was parsed: check info->status, then
 * pt_yt_find_itag(). Whatever the result, info holds only what was filled in: free it with
 * pt_yt_info_free().
 */
int pt_yt_player(pt_http_client *c, const char *video_id, const char *visitor,
                 const pt_yt_options *opt, pt_yt_info *info);

void pt_yt_info_free(pt_yt_info *info);

/* The first format with this itag that has a plain URL, or NULL. */
const pt_yt_format *pt_yt_find_itag(const pt_yt_info *info, int itag);

/* The first format with this itag that has a URL or a cipher, or NULL (for the WEB_EMBEDDED answers). */
const pt_yt_format *pt_yt_find_itag_any(const pt_yt_info *info, int itag);

/*
 * The player response of the WEB_EMBEDDED_PLAYER client (the embedded web player, as yt-dlp's web_embedded
 * does it): POST /youtubei/v1/player with wc->context, the playbackContext (signatureTimestamp and
 * encryptedHostFlags) and the headers of that client. The formats come back with url or cipher.
 * Same result rules as pt_yt_player (info->status, pt_yt_find_itag_any()); no retry: the answer is the
 * server's to judge. Errors: PT_YT_E_PARAM for a context that is not a JSON object, a bad visitor or
 * version, or a flags text with characters outside A-Z a-z 0-9 - _ = %.
 */
int pt_yt_web_player(pt_http_client *c, const char *video_id, const pt_yt_web_context *wc,
                     const pt_yt_options *opt, pt_yt_info *info);

/* The player response text (as YouTube sends it) into info, the same as the answer of a player request. */
int pt_yt_parse_player(const void *data, size_t len, pt_yt_info *info);

/*
 * Waits until googlevideo answers the first range of a stream URL with 206. Measured on 2026-12-12 with the
 * web_embedded URLs: a range asked for within about a second of the player response is refused with 403 in about
 * half the cases; after 2 s none was. So the probe (bytes=0-1023) starts 2 s after the player response and is
 * repeated every second until max_ms has passed (counted from the start of this call, the 2 s included).
 * Returns PT_YT_OK when a probe got 206, else PT_YT_E_HTTP with *last_status (the last answer; 0 without one).
 * Blocks the calling thread (the video lane).
 */
int pt_yt_stream_ready(pt_http_client *c, const char *url, int max_ms, int *last_status);

/* Human-readable text for a PT_YT_* code. Never NULL. */
const char *pt_yt_strerror(int err);

#endif /* PT_YT_H */
