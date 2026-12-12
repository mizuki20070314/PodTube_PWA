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
    char *quality;           /* qualityLabel, e.g. "360p" (may be NULL) */
} pt_yt_format;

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

/* Human-readable text for a PT_YT_* code. Never NULL. */
const char *pt_yt_strerror(int err);

#endif /* PT_YT_H */
