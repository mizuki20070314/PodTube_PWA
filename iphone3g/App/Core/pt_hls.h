/*
 * pt_hls.h -- HLS playlist parsing (the subset of RFC 8216 that the PodTube media relay
 * uses) and the helpers for packed audio: ID3v2 tag size, ADTS frame headers, and URI
 * resolution. Portable C99, no Objective-C.
 *
 * Parsed strings are views (pt_str) into the caller's text buffer: the text must stay alive
 * while the parsed structure is used. Only the arrays are allocated; free them with the
 * matching *_free() call (safe on a zeroed or partly filled structure).
 */
#ifndef PT_HLS_H
#define PT_HLS_H

#include <stddef.h>

typedef struct pt_str {
    const char *p;     /* not NUL-terminated */
    size_t n;          /* byte length; 0 for an absent value */
} pt_str;

typedef struct pt_hls_variant {
    pt_str uri;        /* the line after #EXT-X-STREAM-INF */
    long bandwidth;    /* BANDWIDTH, 0 if absent */
    int height;        /* min(width, height) of RESOLUTION, 0 if absent */
    pt_str codecs;     /* CODECS, quotes removed */
    pt_str audio;      /* AUDIO (group id), quotes removed; empty if absent */
} pt_hls_variant;

typedef struct pt_hls_media {
    pt_str type;       /* TYPE: AUDIO, VIDEO, SUBTITLES, CLOSED-CAPTIONS */
    pt_str group;      /* GROUP-ID */
    pt_str name;       /* NAME */
    pt_str language;   /* LANGUAGE */
    pt_str uri;        /* URI; empty if absent */
    int is_default;    /* DEFAULT=YES */
} pt_hls_media;

typedef struct pt_hls_master {
    pt_hls_variant *variants;
    size_t n_variants;
    pt_hls_media *media;
    size_t n_media;
} pt_hls_master;

typedef struct pt_hls_segment {
    pt_str uri;
    double duration;   /* seconds, from the #EXTINF before it (0 if none) */
} pt_hls_segment;

typedef struct pt_hls_playlist {
    pt_hls_segment *segments;
    size_t n_segments;
    long media_sequence;     /* #EXT-X-MEDIA-SEQUENCE, 0 if absent */
    double target_duration;  /* #EXT-X-TARGETDURATION, 0 if absent */
    int ended;               /* #EXT-X-ENDLIST present (VOD) */
    int has_map;             /* #EXT-X-MAP present: fragmented MP4, not packed audio */
    int encrypted;           /* #EXT-X-KEY whose METHOD is not NONE */
} pt_hls_playlist;

/* Master playlist. Returns 0, or -1 if the text is not an HLS playlist or memory ran out. */
int pt_hls_parse_master(const char *text, size_t len, pt_hls_master *out);
void pt_hls_master_free(pt_hls_master *m);

/*
 * Which audio rendition to play: the index into m->media, or -1 when there is none.
 * Preference: the audio group of the first variant that uses AAC-LC (mp4a.40.2); else the
 * group of the first variant that names an audio group; else the first AUDIO rendition.
 * Inside the group, the rendition with DEFAULT=YES, else the first one.
 */
long pt_hls_pick_audio(const pt_hls_master *m);

/* Media playlist. Returns 0, or -1 if the text is not an HLS playlist or memory ran out. */
int pt_hls_parse_media(const char *text, size_t len, pt_hls_playlist *out);
void pt_hls_playlist_free(pt_hls_playlist *p);
double pt_hls_total_duration(const pt_hls_playlist *p);

/*
 * ID3v2 tag at the start of p: its total size in bytes (header, body and footer), or 0 when
 * p does not start with an ID3v2 header. The caller checks that the tag fits in len.
 */
size_t pt_id3_tag_size(const unsigned char *p, size_t len);

/* Length of the ADTS frame whose header starts at p (header included), or 0 if p is not one. */
int pt_adts_frame_length(const unsigned char *p, size_t len);

/* Offset of the first valid ADTS header at or after start, or len if there is none. */
size_t pt_adts_find_sync(const unsigned char *p, size_t len, size_t start);

/*
 * Resolves ref against base (RFC 3986 subset: absolute URL, scheme-relative "//host",
 * absolute path "/x", or relative path). Writes a NUL-terminated URL to out.
 * Returns 0, or -1 if base is not http(s), or the result does not fit in out_size.
 */
int pt_url_resolve(const char *base, size_t base_len, const char *ref, size_t ref_len,
                   char *out, size_t out_size);

#endif /* PT_HLS_H */
