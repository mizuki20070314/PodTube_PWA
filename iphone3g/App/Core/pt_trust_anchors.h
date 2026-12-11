/*
 * pt_trust_anchors.h -- the root CAs this app trusts for HTTPS.
 *
 * The table itself is generated into pt_trust_anchors.c by tools/gen_trust_anchors.py
 * from the PEM files in tools/roots/. Do not hand-edit the .c file.
 */
#ifndef PT_TRUST_ANCHORS_H
#define PT_TRUST_ANCHORS_H

#include <stddef.h>
#include "bearssl.h"

extern const br_x509_trust_anchor pt_trust_anchors[];
extern const size_t pt_trust_anchor_count;

#endif /* PT_TRUST_ANCHORS_H */
