// aatls.cpp - see aatls.h.
#include <string.h>
#include "aatls.h"

// ---- the phone's certificate: its key taken, nothing checked (as the bench and OpenAuto)

// ---- DER, as little as a certificate's key needs

// The element at *at: its tag, its value (val, len); *at past it; false - broken (or longer than the data).
static bool Tlv(const unsigned char* d, int n, int* at, int* tag, const unsigned char** val, int* len)
{
    if (*at + 2 > n)
        return false;
    *tag = d[(*at)++];
    int l = d[(*at)++];
    if (l & 0x80) {   // the long form: the length in the next 1 or 2 bytes
        int k = l & 0x7F;
        if (k < 1 || k > 2 || *at + k > n)
            return false;
        for (l = 0; k--; )
            l = l << 8 | d[(*at)++];
    }
    if (l > n - *at)
        return false;
    *val = d + *at;
    *len = l;
    *at += l;
    return true;
}

static bool Into(const unsigned char** d, int* n, int tag)   // the element must be this one: now inside it
{
    int at = 0, t, len;
    const unsigned char* v;
    if (!Tlv(*d, *n, &at, &t, &v, &len) || t != tag)
        return false;
    *d = v;
    *n = len;
    return true;
}

static bool Skip(const unsigned char* d, int n, int* at, int count)
{
    int t, len;
    const unsigned char* v;
    for (int i = 0; i < count; i++)
        if (!Tlv(d, n, at, &t, &v, &len))
            return false;
    return true;
}

static bool Integer(const unsigned char* d, int n, int* at, unsigned char** out, size_t* outLen)
{
    int t, len;
    const unsigned char* v;
    if (!Tlv(d, n, at, &t, &v, &len) || t != 0x02 || !len)
        return false;
    while (len > 1 && !v[0]) {   // its sign byte
        v++;
        len--;
    }
    *out = (unsigned char*)v;
    *outLen = len;
    return true;
}

// The certificate's SubjectPublicKeyInfo: inside it in *d, *n
static bool Spki(const unsigned char* der, int len, const unsigned char** d, int* n)
{
    int at = 0;
    *d = der;
    *n = len;
    if (!Into(d, n, 0x30) || !Into(d, n, 0x30))   // the certificate, its TBS part
        return false;
    bool v3 = *n && (*d)[0] == 0xa0;   // [0] version (none in v1)
    if (!Skip(*d, *n, &at, v3 ? 6 : 5))   // serial, signature algorithm, issuer, validity, subject
        return false;
    *d += at;
    *n -= at;
    return Into(d, n, 0x30);
}

static bool RsaAlgorithm(const unsigned char* d, int n, int* at)   // rsaEncryption; *at past it
{
    static const unsigned char kRsa[11] = { 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
    const unsigned char* alg = d;
    int an = n;
    return Into(&alg, &an, 0x30) && an >= 11 && !memcmp(alg, kRsa, 11) && Skip(d, n, at, 1);
}

bool AaCertRsaKey(const unsigned char* der, int len, br_rsa_public_key* key)
{
    const unsigned char* d;
    int n, at = 0;
    if (!Spki(der, len, &d, &n) || !RsaAlgorithm(d, n, &at))
        return false;
    d += at;
    n -= at;
    if (!Into(&d, &n, 0x03) || !n || d[0])   // BIT STRING, no unused bits
        return false;
    d++;
    n--;
    at = 0;
    return Into(&d, &n, 0x30) && Integer(d, n, &at, &key->n, &key->nlen) && Integer(d, n, &at, &key->e, &key->elen);
}

// ---- the phone's certificate: its RSA key taken, nothing checked

static void AnyStartChain(const br_x509_class** ctx, const char*)
{
    AaAnyX509* x = (AaAnyX509*)ctx;
    x->certs = 0;
    x->len = 0;
}

static void AnyStartCert(const br_x509_class**, uint32_t)
{
}

static void AnyAppend(const br_x509_class** ctx, const unsigned char* buf, size_t len)
{
    AaAnyX509* x = (AaAnyX509*)ctx;
    if (x->certs)   // only the phone's own (the chain's first)
        return;
    if (x->len + (int)len <= (int)sizeof(x->der))
        memcpy(x->der + x->len, buf, len);
    x->len += (int)len;
}

static void AnyEndCert(const br_x509_class** ctx)
{
    ((AaAnyX509*)ctx)->certs++;
}

static unsigned AnyEndChain(const br_x509_class** ctx)
{
    AaAnyX509* x = (AaAnyX509*)ctx;
    x->pkey.key_type = BR_KEYTYPE_RSA;
    return x->certs && x->len <= (int)sizeof(x->der) && AaCertRsaKey(x->der, x->len, &x->pkey.key.rsa) ? 0 :
           BR_ERR_X509_EMPTY_CHAIN;
}

static const br_x509_pkey* AnyKey(const br_x509_class* const* ctx, unsigned* usages)
{
    if (usages)
        *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
    return &((AaAnyX509*)ctx)->pkey;
}

static const br_x509_class kAnyX509 = { sizeof(AaAnyX509), AnyStartChain, AnyStartCert, AnyAppend, AnyEndCert,
                                        AnyEndChain, AnyKey };

// ---- PEM

struct Pem { unsigned char* out; int n, cap; };

static void PemOut(void* ctx, const void* buf, size_t len)
{
    Pem* p = (Pem*)ctx;
    if (p->n + (int)len <= p->cap)
        memcpy(p->out + p->n, buf, len);
    p->n += (int)len;
}

// The first object of PEM text decoded into out: its length, 0 none (or too big).
static int PemDecode(const char* pem, int len, unsigned char* out, int cap)
{
    br_pem_decoder_context pc;
    Pem p = { out, 0, cap };
    br_pem_decoder_init(&pc);
    bool in = false;
    while (len > 0) {
        size_t used = br_pem_decoder_push(&pc, pem, len);
        pem += used;
        len -= (int)used;
        int ev = br_pem_decoder_event(&pc);
        if (ev == BR_PEM_BEGIN_OBJ) {
            br_pem_decoder_setdest(&pc, PemOut, &p);
            in = true;
        } else if (ev == BR_PEM_END_OBJ && in) {
            return p.n <= cap ? p.n : 0;
        } else if (ev == BR_PEM_ERROR) {
            return 0;
        }
    }
    return 0;
}

bool AaTlsInit(AaTls* t, const char* certPem, int certLen, const char* keyPem, int keyLen)
{
    memset(t, 0, sizeof(*t));
    int n = PemDecode(certPem, certLen, t->der, sizeof(t->der));
    static unsigned char keyDer[4096];
    int k = PemDecode(keyPem, keyLen, keyDer, sizeof(keyDer));
    if (!n || !k)
        return false;
    br_skey_decoder_init(&t->skey);
    br_skey_decoder_push(&t->skey, keyDer, k);
    if (br_skey_decoder_last_error(&t->skey) || br_skey_decoder_key_type(&t->skey) != BR_KEYTYPE_RSA)
        return false;
    t->key = *br_skey_decoder_get_rsa(&t->skey);   // (its parts stay in t->skey)
    t->chain.data = t->der;
    t->chain.data_len = n;
    return true;
}

void AaTlsStart(AaTls* t, const void* seed, int seedLen)
{
    static br_x509_minimal_context unused;   // (init_full wants one; ours takes its place)
    br_ssl_client_init_full(&t->cc, &unused, 0, 0);
    t->x509.vtable = &kAnyX509;
    br_ssl_engine_set_x509(&t->cc.eng, &t->x509.vtable);
    br_ssl_engine_set_versions(&t->cc.eng, BR_TLS12, BR_TLS12);
    br_ssl_client_set_single_rsa(&t->cc, &t->chain, 1, &t->key, br_rsa_pkcs1_sign_get_default());
    br_ssl_engine_set_buffer(&t->cc.eng, t->io, sizeof(t->io), 1);
    br_ssl_engine_inject_entropy(&t->cc.eng, seed, seedLen);
    br_ssl_client_reset(&t->cc, 0, 0);
}

bool AaTlsReady(AaTls* t)
{
    return (br_ssl_engine_current_state(&t->cc.eng) & BR_SSL_SENDAPP) != 0;
}

int AaTlsError(AaTls* t)
{
    return br_ssl_engine_last_error(&t->cc.eng);
}

int AaTlsOut(AaTls* t, u8* out, int cap)
{
    int n = 0;
    size_t len;
    unsigned char* rec;
    while (n < cap && (rec = br_ssl_engine_sendrec_buf(&t->cc.eng, &len)) != 0) {
        int k = (int)len < cap - n ? (int)len : cap - n;
        memcpy(out + n, rec, k);
        br_ssl_engine_sendrec_ack(&t->cc.eng, k);
        n += k;
    }
    return n;
}

static void Feed(AaTls* t)   // the kept records into BearSSL, as much as it takes now
{
    size_t room;
    unsigned char* buf;
    while (t->pendLen && (buf = br_ssl_engine_recvrec_buf(&t->cc.eng, &room)) != 0) {
        int k = (int)room < t->pendLen ? (int)room : t->pendLen;
        memcpy(buf, t->pend, k);
        br_ssl_engine_recvrec_ack(&t->cc.eng, k);
        memmove(t->pend, t->pend + k, t->pendLen - k);
        t->pendLen -= k;
    }
}

bool AaTlsIn(AaTls* t, const u8* rec, int len)
{
    if (t->pendLen + len > (int)sizeof(t->pend))
        return false;
    memcpy(t->pend + t->pendLen, rec, len);
    t->pendLen += len;
    Feed(t);
    return !AaTlsError(t);
}

bool AaTlsWrite(AaTls* t, const u8* plain, int len)
{
    while (len > 0) {
        size_t room;
        unsigned char* buf = br_ssl_engine_sendapp_buf(&t->cc.eng, &room);
        if (!buf)
            return false;
        int k = (int)room < len ? (int)room : len;
        memcpy(buf, plain, k);
        br_ssl_engine_sendapp_ack(&t->cc.eng, k);
        plain += k;
        len -= k;
    }
    br_ssl_engine_flush(&t->cc.eng, 0);
    return true;
}

int AaTlsRead(AaTls* t, u8* plain, int cap)
{
    int n = 0;
    size_t len;
    unsigned char* buf;
    for (;;) {
        while (n < cap && (buf = br_ssl_engine_recvapp_buf(&t->cc.eng, &len)) != 0) {
            int k = (int)len < cap - n ? (int)len : cap - n;
            memcpy(plain + n, buf, k);
            br_ssl_engine_recvapp_ack(&t->cc.eng, k);
            n += k;
        }
        int before = t->pendLen;
        Feed(t);   // (the data read: the next records go in)
        if (n >= cap || t->pendLen == before)
            return n;
    }
}
