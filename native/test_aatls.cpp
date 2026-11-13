// Android Auto's TLS (aatls.h) on the PC: our client against a BearSSL server in the same process (the phone's
// part), the bytes passed by hand as the frames would carry them. Needs ..\tools\hu_cert.pem / hu_key.pem
// (tools/get_cert.py) - the server uses the same certificate; without them the test says so and passes.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "aatls.h"

static int s_checks, s_failed;

static void Check(bool ok, const char* what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("FAIL: %s\n", what);
    }
}

static char* ReadFile(const char* path, int* len)
{
    FILE* f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *len = (int)ftell(f);
    fseek(f, 0, SEEK_SET);
    char* d = (char*)malloc(*len);
    fread(d, 1, *len, f);
    fclose(f);
    return d;
}

static AaTls                 s_tls;
static br_ssl_server_context s_sc;
static unsigned char         s_sio[BR_SSL_BUFSIZE_BIDI];

static int ServerOut(u8* out, int cap)   // the phone's records to send
{
    int n = 0;
    size_t len;
    unsigned char* rec;
    while (n < cap && (rec = br_ssl_engine_sendrec_buf(&s_sc.eng, &len)) != 0) {
        int k = (int)len < cap - n ? (int)len : cap - n;
        memcpy(out + n, rec, k);
        br_ssl_engine_sendrec_ack(&s_sc.eng, k);
        n += k;
    }
    return n;
}

static void ServerIn(const u8* rec, int len)
{
    while (len > 0) {
        size_t room;
        unsigned char* buf = br_ssl_engine_recvrec_buf(&s_sc.eng, &room);
        if (!buf)
            return;
        int k = (int)room < len ? (int)room : len;
        memcpy(buf, rec, k);
        br_ssl_engine_recvrec_ack(&s_sc.eng, k);
        rec += k;
        len -= k;
    }
}

static void Pass()   // the records both ways until neither has any
{
    static u8 b[40000];
    for (int i = 0; i < 20; i++) {
        int c = AaTlsOut(&s_tls, b, sizeof(b));
        if (c)
            ServerIn(b, c);
        int s = ServerOut(b, sizeof(b));
        if (s)
            AaTlsIn(&s_tls, b, s);
        if (!c && !s)
            return;
    }
}

// Certificates made by a script (tools-like DER): v1 (no version), v3 ([0] version), a long issuer (two-byte
// lengths), an EC key; then cut and wrong ones.
static void TestCertKey()
{
    static const unsigned char v1[] = {
        0x30, 0x2e, 0x30, 0x27, 0x02, 0x01, 0x05, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00, 0x30, 0x1a, 0x30,
        0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x09, 0x00, 0x30,
        0x06, 0x02, 0x01, 0x61, 0x02, 0x01, 0x03, 0x30, 0x00, 0x03, 0x01, 0x00, };
    static const unsigned char v3[] = {
        0x30, 0x36, 0x30, 0x2f, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x05, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00,
        0x30, 0x00, 0x30, 0x1d, 0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05,
        0x00, 0x03, 0x0c, 0x00, 0x30, 0x09, 0x02, 0x02, 0x00, 0xc3, 0x02, 0x03, 0x01, 0x00, 0x01, 0x30, 0x00, 0x03,
        0x01, 0x00, };
    static const unsigned char lng[] = {
        0x30, 0x81, 0xcc, 0x30, 0x81, 0xc4, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x05, 0x30, 0x00, 0x30, 0x81,
        0x96, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31,
        0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x31, 0x30, 0x00, 0x30, 0x00, 0x30, 0x1b, 0x30, 0x0d, 0x06, 0x09, 0x2a,
        0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x0a, 0x00, 0x30, 0x07, 0x02, 0x02, 0x00,
        0xc3, 0x02, 0x01, 0x03, 0x30, 0x00, 0x03, 0x01, 0x00, };
    static const unsigned char ec[] = {
        0x30, 0x32, 0x30, 0x2b, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x05, 0x30, 0x00, 0x30, 0x00, 0x30, 0x00,
        0x30, 0x00, 0x30, 0x19, 0x30, 0x0b, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x05, 0x00, 0x03,
        0x0a, 0x00, 0x30, 0x07, 0x02, 0x02, 0x00, 0xc3, 0x02, 0x01, 0x03, 0x30, 0x00, 0x03, 0x01, 0x00, };
    br_rsa_public_key k;
    Check(AaCertRsaKey(v1, sizeof(v1), &k) && k.nlen == 1 && k.n[0] == 0x61 && k.elen == 1 && k.e[0] == 3,
          "cert key: v1 (no version) - n and e");
    Check(AaCertRsaKey(v3, sizeof(v3), &k) && k.nlen == 1 && k.n[0] == 0xc3 && k.elen == 3 && k.e[0] == 1 &&
          k.e[2] == 1, "cert key: v3 ([0] version skipped), n's leading zero dropped");
    Check(AaCertRsaKey(lng, sizeof(lng), &k) && k.nlen == 1 && k.n[0] == 0xc3, "cert key: two-byte lengths");
    Check(!AaCertRsaKey(ec, sizeof(ec), &k), "cert key: an EC key - false");
    Check(!AaCertRsaKey(v3, sizeof(v3) - 10, &k) && !AaCertRsaKey(v3, 1, &k), "cert key: cut short - false");
    Check(!AaCertRsaKey(v3 + 2, sizeof(v3) - 2, &k), "cert key: not a certificate - false");
    bool cut = false;
    for (int n = 0; n < (int)sizeof(v3) - 5; n++)   // (the last 5 bytes: the signature, not read)
        cut = cut || AaCertRsaKey(v3, n, &k);
    Check(!cut, "cert key: cut at any length before the key's end - false");
    unsigned char m[sizeof(lng)];
    memcpy(m, lng, sizeof(lng));
    m[1] = 0x83;   // a 3-byte length form
    Check(!AaCertRsaKey(m, sizeof(m), &k), "cert key: a length in 3 bytes - false");
    m[1] = 0x80;   // indefinite
    Check(!AaCertRsaKey(m, sizeof(m), &k), "cert key: an indefinite length - false");
    // offsets in v3 (from the script): 39 BIT STRING's unused bits, 42 n's tag, 43 n's length, 47 e's tag
    memcpy(m, v3, sizeof(v3));
    m[39] = 0x01;
    Check(!AaCertRsaKey(m, sizeof(v3), &k), "cert key: unused bits in the BIT STRING - false");
    memcpy(m, v3, sizeof(v3));
    m[42] = 0x04;
    Check(!AaCertRsaKey(m, sizeof(v3), &k), "cert key: n not an INTEGER - false");
    memcpy(m, v3, sizeof(v3));
    m[47] = 0x04;
    Check(!AaCertRsaKey(m, sizeof(v3), &k), "cert key: e not an INTEGER - false");
    memcpy(m, v3, sizeof(v3));
    m[44] = 0x00;
    m[45] = 0x00;   // n = 00 00: stays one byte (0)
    Check(AaCertRsaKey(m, sizeof(v3), &k) && k.nlen == 1 && k.n[0] == 0, "cert key: n all zeros - one byte left");
    memcpy(m, v3, sizeof(v3));
    m[25] = 0x0a;   // the algorithm's OID longer than rsaEncryption's (its length byte)
    Check(!AaCertRsaKey(m, sizeof(v3), &k), "cert key: a broken algorithm - false");
}

int main()
{
    TestCertKey();
    int cl = 0, kl = 0;
    char* cert = ReadFile("..\\tools\\hu_cert.pem", &cl);
    char* key = ReadFile("..\\tools\\hu_key.pem", &kl);
    if (!cert || !key) {
        printf("test_aatls: no ..\\tools\\hu_cert.pem / hu_key.pem (tools\\get_cert.py) - skipped\n");
        return 0;
    }
    Check(!AaTlsInit(&s_tls, "junk", 4, key, kl), "init: no certificate - false");
    Check(!AaTlsInit(&s_tls, cert, cl, cert, cl), "init: a certificate for the key - false");
    Check(AaTlsInit(&s_tls, cert, cl, key, kl), "init: the unit's certificate and RSA key");
    // the phone: a BearSSL server with the same certificate and key
    br_ssl_server_init_full_rsa(&s_sc, &s_tls.chain, 1, &s_tls.key);
    br_ssl_engine_set_buffer(&s_sc.eng, s_sio, sizeof(s_sio), 1);
    static const char seed[] = "the phone's own randomness, for the test";
    br_ssl_engine_inject_entropy(&s_sc.eng, seed, sizeof(seed));
    br_ssl_server_reset(&s_sc);
    AaTlsStart(&s_tls, "the unit's randomness", 21);
    Check(!AaTlsReady(&s_tls), "start: not ready before the handshake");
    Check(!AaTlsWrite(&s_tls, (const u8*)"x", 1), "write: not before the handshake");
    Pass();
    Check(AaTlsReady(&s_tls) && !AaTlsError(&s_tls), "handshake: done, no error");
    Check(br_ssl_engine_get_version(&s_tls.cc.eng) == BR_TLS12, "handshake: TLS 1.2");
    // the unit -> the phone
    static const u8 msg[] = { 0x00, 0x06, 0x0a, 0x03, 'a', 'b', 'c' };
    Check(AaTlsWrite(&s_tls, msg, sizeof(msg)), "write: a message");
    static u8 rec[40000], plain[40000];
    int n = AaTlsOut(&s_tls, rec, sizeof(rec));
    Check(n > (int)sizeof(msg) && memcmp(rec, msg, sizeof(msg)), "write: records out, not the plain bytes");
    ServerIn(rec, n);
    size_t len = 0;
    unsigned char* got = br_ssl_engine_recvapp_buf(&s_sc.eng, &len);
    Check(got && len == sizeof(msg) && !memcmp(got, msg, len), "the phone reads it back");
    if (got)
        br_ssl_engine_recvapp_ack(&s_sc.eng, len);
    // the phone -> the unit: two records in one go (as one frame may carry), then a big one
    n = 0;
    for (int i = 0; i < 2; i++) {   // (each record taken before the next is written: BearSSL holds one at a time)
        size_t room;
        unsigned char* b = br_ssl_engine_sendapp_buf(&s_sc.eng, &room);
        if (!b)
            break;
        memcpy(b, i ? "second" : "first ", 6);
        br_ssl_engine_sendapp_ack(&s_sc.eng, 6);
        br_ssl_engine_flush(&s_sc.eng, 0);
        n += ServerOut(rec + n, sizeof(rec) - n);
    }
    Check(AaTlsIn(&s_tls, rec, n), "in: two records at once");
    int p = AaTlsRead(&s_tls, plain, sizeof(plain));
    Check(p == 12 && !memcmp(plain, "first second", 12), "read: both, in order");
    Check(AaTlsRead(&s_tls, plain, sizeof(plain)) == 0, "read: nothing more");
    static u8 big[12000];
    for (int i = 0; i < (int)sizeof(big); i++)
        big[i] = (u8)(i * 7);
    int put = 0;
    n = 0;
    while (put < (int)sizeof(big)) {
        size_t room;
        unsigned char* b = br_ssl_engine_sendapp_buf(&s_sc.eng, &room);
        if (!b)
            break;
        int k = (int)room < (int)sizeof(big) - put ? (int)room : (int)sizeof(big) - put;
        memcpy(b, big + put, k);
        br_ssl_engine_sendapp_ack(&s_sc.eng, k);
        put += k;
        br_ssl_engine_flush(&s_sc.eng, 0);
        n += ServerOut(rec + n, sizeof(rec) - n);
    }
    Check(AaTlsIn(&s_tls, rec, 3) && AaTlsIn(&s_tls, rec + 3, n - 3), "in: a record given in pieces");
    p = AaTlsRead(&s_tls, plain, sizeof(plain));
    Check(p == (int)sizeof(big) && !memcmp(plain, big, sizeof(big)), "read: 12000 bytes back whole");
    static u8 junk[64];
    memset(junk, 0x17, sizeof(junk));
    junk[3] = 0;
    junk[4] = 59;
    // small rooms: out and read in pieces (a fresh message each)
    Check(AaTlsWrite(&s_tls, big, 3000), "write: 3000 bytes");
    int got1 = AaTlsOut(&s_tls, rec, 10), got2 = AaTlsOut(&s_tls, rec + 10, sizeof(rec) - 10);
    Check(got1 == 10 && got2 > 3000 - 10, "out: 10 bytes into a room of 10, the rest after");
    ServerIn(rec, got1 + got2);
    got = br_ssl_engine_recvapp_buf(&s_sc.eng, &len);
    Check(got && len == 3000 && !memcmp(got, big, 3000), "the phone reads the 3000 back");
    if (got)
        br_ssl_engine_recvapp_ack(&s_sc.eng, len);
    size_t room;
    unsigned char* sb = br_ssl_engine_sendapp_buf(&s_sc.eng, &room);
    memcpy(sb, big, 500);
    br_ssl_engine_sendapp_ack(&s_sc.eng, 500);
    br_ssl_engine_flush(&s_sc.eng, 0);
    n = ServerOut(rec, sizeof(rec));
    AaTlsIn(&s_tls, rec, n);
    int r1 = AaTlsRead(&s_tls, plain, 7), r2 = AaTlsRead(&s_tls, plain + 7, sizeof(plain) - 7);
    Check(r1 == 7 && r2 == 493 && !memcmp(plain, big, 500), "read: 7 into a room of 7, the rest after");
    static u8 flood[BR_SSL_BUFSIZE_INPUT * 2 + 1];
    Check(!AaTlsIn(&s_tls, flood, sizeof(flood)), "in: more than can be kept - false");
    Check(!AaTlsIn(&s_tls, junk, sizeof(junk)) && AaTlsError(&s_tls), "in: a forged record - broken, an error");
    printf("test_aatls: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed;
}
