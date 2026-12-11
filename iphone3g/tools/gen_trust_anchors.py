#!/usr/bin/env python3
"""Generate App/Core/pt_trust_anchors.c from the PEM roots in tools/roots/.

Stdlib only (Python 3.7+). The output is a table of BearSSL `br_x509_trust_anchor`
entries: the raw DER subject DN, the CA flag (from basicConstraints), and the public key
(RSA modulus/exponent, or EC curve id and uncompressed point). BearSSL's own
`brssl ta` tool does the same extraction; this is a small re-implementation of the
parts we need, with extra sanity checks:

  * every input must be a self-signed CA certificate (issuer == subject, basicConstraints
    cA=TRUE), otherwise generation fails;
  * RSA roots must verify their own signature (PKCS#1 v1.5 with SHA-256/384/512);
  * the output is deterministic, so `--check` can be used in CI to detect drift.

usage:
    python tools/gen_trust_anchors.py            # (re)write App/Core/pt_trust_anchors.c
    python tools/gen_trust_anchors.py --check    # exit 1 if the file is out of date
"""

import base64
import glob
import hashlib
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
ROOTS_DIR = os.path.join(ROOT, "tools", "roots")
OUT_PATH = os.path.join(ROOT, "App", "Core", "pt_trust_anchors.c")

OID_RSA_ENCRYPTION = bytes.fromhex("2a864886f70d010101")   # 1.2.840.113549.1.1.1
OID_EC_PUBLIC_KEY = bytes.fromhex("2a8648ce3d0201")       # 1.2.840.10045.2.1
OID_BASIC_CONSTRAINTS = bytes.fromhex("551d13")           # 2.5.29.19
CURVES = {
    bytes.fromhex("2a8648ce3d030107"): (23, "BR_EC_secp256r1"),  # P-256
    bytes.fromhex("2b81040022"): (24, "BR_EC_secp384r1"),        # P-384
    bytes.fromhex("2b81040023"): (25, "BR_EC_secp521r1"),        # P-521
}
# RSA PKCS#1 v1.5 signature algorithms: signature OID -> (hash name, DigestInfo prefix)
SIG_HASHES = {
    bytes.fromhex("2a864886f70d01010b"): ("sha256", bytes.fromhex("3031300d060960864801650304020105000420")),
    bytes.fromhex("2a864886f70d01010c"): ("sha384", bytes.fromhex("3041300d060960864801650304020205000430")),
    bytes.fromhex("2a864886f70d01010d"): ("sha512", bytes.fromhex("3051300d060960864801650304020305000440")),
}


class GenError(Exception):
    pass


def tlv(buf, off, end):
    """Parse the DER TLV at buf[off:end]. Returns (tag, content_start, content_end)."""
    if off + 2 > end:
        raise GenError("truncated TLV header at offset %d" % off)
    tag = buf[off]
    if tag & 0x1F == 0x1F:
        raise GenError("multi-byte DER tags are not supported")
    length = buf[off + 1]
    p = off + 2
    if length & 0x80:
        n = length & 0x7F
        if n == 0 or n > 4:
            raise GenError("unsupported DER length form")
        if p + n > end:
            raise GenError("truncated DER length")
        length = int.from_bytes(buf[p:p + n], "big")
        p += n
    cend = p + length
    if cend > end:
        raise GenError("DER length runs past its container")
    return tag, p, cend


def strip_zeros(b):
    i = 0
    while i < len(b) - 1 and b[i] == 0:
        i += 1
    return b[i:]


def read_pem(path):
    label = None
    body = []
    inside = False
    with open(path, "r", encoding="utf-8") as f:
        for line in f:
            s = line.strip()
            if s.startswith("# Label:"):
                label = s[len("# Label:"):].strip()
            if s == "-----BEGIN CERTIFICATE-----":
                inside = True
            elif s == "-----END CERTIFICATE-----":
                break
            elif inside and s:
                body.append(s)
    if not body:
        raise GenError("%s: no CERTIFICATE block" % path)
    return label, base64.b64decode("".join(body), validate=True)


def verify_rsa_self_signature(tbs, sig_oid, sig, n, e):
    if sig_oid not in SIG_HASHES:
        raise GenError("unsupported self-signature algorithm %s" % sig_oid.hex())
    hname, prefix = SIG_HASHES[sig_oid]
    k = len(n)
    em = pow(int.from_bytes(sig, "big"), e, int.from_bytes(n, "big"))
    em_bytes = em.to_bytes(k, "big")
    digest = hashlib.new(hname, tbs).digest()
    expected_tail = prefix + digest
    ps_len = k - 3 - len(expected_tail)
    expected = b"\x00\x01" + b"\xff" * ps_len + b"\x00" + expected_tail
    if em_bytes != expected:
        raise GenError("self-signature does not verify")


def parse_root(der):
    tag, c0, c1 = tlv(der, 0, len(der))
    if tag != 0x30:
        raise GenError("certificate is not a SEQUENCE")
    tbs_tag, t0, t1 = tlv(der, c0, c1)
    if tbs_tag != 0x30:
        raise GenError("tbsCertificate is not a SEQUENCE")
    tbs_raw_start = c0  # the TBS TLV (header included) spans der[c0:t1]
    pos = t0
    if der[pos] == 0xA0:  # [0] version
        _, _, pos = tlv(der, pos, t1)
    _, _, pos = tlv(der, pos, t1)  # serialNumber
    _, _, pos = tlv(der, pos, t1)  # signature algorithm
    i0 = pos
    _, _, pos = tlv(der, pos, t1)  # issuer Name
    issuer = der[i0:pos]
    _, _, pos = tlv(der, pos, t1)  # validity
    s0 = pos
    _, _, pos = tlv(der, pos, t1)  # subject Name
    subject = der[s0:pos]

    # subjectPublicKeyInfo
    _, k0, k1 = tlv(der, pos, t1)
    pos = k1
    _, a0, a1 = tlv(der, k0, k1)  # AlgorithmIdentifier
    _, o0, o1 = tlv(der, a0, a1)
    oid = der[o0:o1]
    params = None
    if a1 > o1:
        _, p0, p1 = tlv(der, o1, a1)
        params = der[p0:p1]
    bs_tag, b0, b1 = tlv(der, a1, k1)  # subjectPublicKey BIT STRING
    if bs_tag != 0x03 or der[b0] != 0:
        raise GenError("subjectPublicKey is not a plain BIT STRING")
    key = der[b0 + 1:b1]

    info = {"subject": subject, "issuer": issuer, "is_ca": False}

    # Extensions ([3] EXPLICIT), needed for basicConstraints.
    while pos < t1:
        ext_tag = der[pos]
        _, e0, e1 = tlv(der, pos, t1)
        if ext_tag == 0xA3:
            _, s_start, s_end = tlv(der, e0, e1)
            q = s_start
            while q < s_end:
                _, x0, x1 = tlv(der, q, s_end)
                _, eo0, eo1 = tlv(der, x0, x1)
                ext_oid = der[eo0:eo1]
                r = eo1
                if r < x1 and der[r] == 0x01:  # critical BOOLEAN
                    _, _, r = tlv(der, r, x1)
                _, v0, v1 = tlv(der, r, x1)  # extnValue OCTET STRING
                if ext_oid == OID_BASIC_CONSTRAINTS:
                    value = der[v0:v1]
                    _, bc0, bc1 = tlv(value, 0, len(value))
                    if bc0 < bc1 and value[bc0] == 0x01:
                        _, bo0, bo1 = tlv(value, bc0, bc1)
                        info["is_ca"] = value[bo0] != 0
                q = x1
        pos = e1

    if oid == OID_RSA_ENCRYPTION:
        _, r0, r1 = tlv(key, 0, len(key))  # RSAPublicKey SEQUENCE
        _, n0, n1 = tlv(key, r0, r1)
        _, e0, e1 = tlv(key, n1, r1)
        info["kind"] = "rsa"
        info["n"] = strip_zeros(key[n0:n1])
        info["e"] = strip_zeros(key[e0:e1])
    elif oid == OID_EC_PUBLIC_KEY:
        if params not in CURVES:
            raise GenError("unsupported EC named curve %s" % (params.hex() if params else None))
        if not key or key[0] != 0x04:
            raise GenError("EC public key is not an uncompressed point")
        info["kind"] = "ec"
        info["curve"] = CURVES[params][0]
        info["curve_name"] = CURVES[params][1]
        info["q"] = key
    else:
        raise GenError("unsupported public key algorithm %s" % oid.hex())

    # Self-signature (RSA only; ECDSA roots rely on the bundle fingerprint check).
    # Certificate ::= SEQUENCE { tbsCertificate, signatureAlgorithm, signatureValue }
    _, sa0, sa1 = tlv(der, t1, c1)                  # signatureAlgorithm SEQUENCE
    _, so0, so1 = tlv(der, sa0, sa1)                # its OID
    sig_oid = der[so0:so1]
    _, sb0, sb1 = tlv(der, sa1, c1)                 # signatureValue BIT STRING
    sig = der[sb0 + 1:sb1]
    info["self_signed_checked"] = False
    if info["kind"] == "rsa" and issuer == subject:
        verify_rsa_self_signature(der[tbs_raw_start:t1], sig_oid, sig, info["n"], int.from_bytes(info["e"], "big"))
        info["self_signed_checked"] = True
    return info


def c_array(name, data, indent="\t"):
    out = ["static const unsigned char %s[%d] = {" % (name, len(data))]
    for i in range(0, len(data), 12):
        chunk = data[i:i + 12]
        out.append(indent + ", ".join("0x%02X" % b for b in chunk) + ",")
    out.append("};")
    return "\n".join(out) + "\n"


def generate():
    paths = sorted(glob.glob(os.path.join(ROOTS_DIR, "*.pem")))
    if not paths:
        raise GenError("no PEM files in %s" % ROOTS_DIR)
    parts = []
    entries = []
    total_bytes = 0
    for idx, path in enumerate(paths):
        label, der = read_pem(path)
        info = parse_root(der)
        if not info["is_ca"]:
            raise GenError("%s: not a CA certificate" % os.path.basename(path))
        if info["issuer"] != info["subject"]:
            raise GenError("%s: not self-signed (issuer != subject)" % os.path.basename(path))
        fp = hashlib.sha256(der).hexdigest().upper()
        label = label or os.path.basename(path)
        prefix = "PT_TA%d" % idx
        parts.append("/* [%d] %s\n *     sha256 %s\n *     %s */\n" % (
            idx, label, ":".join(fp[i:i + 2] for i in range(0, 64, 2)),
            "RSA %d-bit" % (len(info["n"]) * 8) if info["kind"] == "rsa" else info["curve_name"]))
        parts.append(c_array(prefix + "_DN", info["subject"]))
        total_bytes += len(info["subject"])
        if info["kind"] == "rsa":
            parts.append(c_array(prefix + "_N", info["n"]))
            parts.append(c_array(prefix + "_E", info["e"]))
            total_bytes += len(info["n"]) + len(info["e"])
            key_init = ("BR_KEYTYPE_RSA,\n\t\t\t{ .rsa = {\n"
                        "\t\t\t\t(unsigned char *)%s_N, sizeof %s_N,\n"
                        "\t\t\t\t(unsigned char *)%s_E, sizeof %s_E,\n"
                        "\t\t\t} }") % (prefix, prefix, prefix, prefix)
        else:
            parts.append(c_array(prefix + "_Q", info["q"]))
            total_bytes += len(info["q"])
            key_init = ("BR_KEYTYPE_EC,\n\t\t\t{ .ec = {\n"
                        "\t\t\t\t%s,\n"
                        "\t\t\t\t(unsigned char *)%s_Q, sizeof %s_Q,\n"
                        "\t\t\t} }") % (info["curve_name"], prefix, prefix)
        entries.append(
            "\t/* [%d] %s */\n"
            "\t{\n"
            "\t\t{ (unsigned char *)%s_DN, sizeof %s_DN },\n"
            "\t\tBR_X509_TA_CA,\n"
            "\t\t{\n"
            "\t\t\t%s\n"
            "\t\t}\n"
            "\t}" % (idx, label, prefix, prefix, key_init))

    header = (
        "/*\n"
        " * pt_trust_anchors.c -- GENERATED by tools/gen_trust_anchors.py. Do not edit.\n"
        " *\n"
        " * The only certificate authorities this app trusts for HTTPS. Sources and\n"
        " * fingerprints: tools/roots/SOURCE.txt. Number of anchors: %d.\n"
        " * Every entry is a self-signed CA root; intermediates come from the server.\n"
        " */\n"
        "#include \"pt_trust_anchors.h\"\n\n" % len(paths)
    )
    body = "\n".join(parts)
    table = (
        "\nconst br_x509_trust_anchor pt_trust_anchors[] = {\n"
        + ",\n".join(entries) + "\n};\n\n"
        + "const size_t pt_trust_anchor_count = sizeof pt_trust_anchors / sizeof pt_trust_anchors[0];\n"
    )
    return header + body + table, len(paths), total_bytes


def main(argv):
    check = "--check" in argv
    text, count, total_bytes = generate()
    if check:
        try:
            with open(OUT_PATH, "r", encoding="ascii", newline="") as f:
                current = f.read()
        except FileNotFoundError:
            current = ""
        if current.replace("\r\n", "\n") != text:
            print("pt_trust_anchors.c is out of date; run tools/gen_trust_anchors.py")
            return 1
        print("pt_trust_anchors.c is up to date (%d anchors)" % count)
        return 0
    os.makedirs(os.path.dirname(OUT_PATH), exist_ok=True)
    with open(OUT_PATH, "w", encoding="ascii", newline="\n") as f:
        f.write(text)
    print("wrote %s: %d anchors, %d bytes of key/DN data" % (OUT_PATH, count, total_bytes))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except GenError as exc:
        print("error: %s" % exc, file=sys.stderr)
        sys.exit(2)
