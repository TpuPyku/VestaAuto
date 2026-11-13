// aatls.h - Android Auto's TLS on the head unit (BearSSL): the unit is the client, with its certificate and key
// (aasdk's, hu_cert.pem / hu_key.pem beside the exe - tools/get_cert.py; not in the repo); the phone's certificate is
// not checked (only its public key is taken), as on the PC bench (2026-11-13: TLS 1.2, ECDHE-RSA-AES128-GCM-SHA256).
// Records go in and out as bytes: the handshake's in messages 3 on the control channel, later every encrypted frame's
// payload - each frame's at once, in the order they came (one stream of numbered records).
#ifndef AATLS_H
#define AATLS_H

#include "bearssl.h"

typedef unsigned char u8;

struct AaAnyX509 {                    // the phone's certificate: its key taken, nothing checked
    const br_x509_class* vtable;
    int                  certs;
    unsigned char        der[4096];   // the phone's own certificate (the chain's first)
    int                  len;
    br_x509_pkey         pkey;
};

// A certificate's RSA public key, its dates and names not read (2026-11-13: BearSSL's decoder refused aasdk's
// certificate - an X.509 v1 - for its times): n and e point into der; false - not a certificate with an RSA key.
bool AaCertRsaKey(const unsigned char* der, int len, br_rsa_public_key* key);

struct AaTls {
    br_ssl_client_context  cc;
    AaAnyX509              x509;
    br_x509_certificate    chain;      // the unit's certificate (DER)
    br_rsa_private_key     key;        // the unit's key
    unsigned char          der[2048];  // the certificate's DER
    br_skey_decoder_context skey;      // (holds the key's parts)
    unsigned char          io[BR_SSL_BUFSIZE_BIDI];
    unsigned char          pend[BR_SSL_BUFSIZE_INPUT * 2];   // records given, not taken by BearSSL yet (it takes the
    int                    pendLen;                          // next one only when the data before is read)
};

// The unit's certificate and key from PEM text; false: not a certificate / not an RSA key.
bool AaTlsInit(AaTls* t, const char* certPem, int certLen, const char* keyPem, int keyLen);
// The handshake begins (seed: randomness for the session).
void AaTlsStart(AaTls* t, const void* seed, int seedLen);
bool AaTlsReady(AaTls* t);   // the handshake done
int  AaTlsError(AaTls* t);   // BearSSL's error, 0 none
// Records to send (the handshake's, or encrypted data's): their bytes into out, 0 none now.
int  AaTlsOut(AaTls* t, u8* out, int cap);
// Records from the phone (a frame's payload; several records or a piece of one): kept until BearSSL takes them -
// AaTlsRead takes the data out and lets the next records in. false - broken, or more than can be kept.
bool AaTlsIn(AaTls* t, const u8* rec, int len);
// Plain bytes to encrypt (all of them, flushed): false - not now (the handshake not done) or broken; then AaTlsOut.
bool AaTlsWrite(AaTls* t, const u8* plain, int len);
// Decrypted bytes: their count, 0 none now.
int  AaTlsRead(AaTls* t, u8* plain, int cap);

#endif
