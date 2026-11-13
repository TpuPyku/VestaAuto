// h264au.h - the H.264 stream as the phone sends it (Android Auto: one access unit, Annex B, a message) and as the
// head unit's decoder takes it (GStreamer omxdecoder: video/x-h264 framed - Annex B access units - or with
// codec_data - avcC and length-prefixed units).
#ifndef H264AU_H
#define H264AU_H

typedef unsigned char u8;

enum { NAL_SLICE = 1, NAL_IDR = 5, NAL_SEI = 6, NAL_SPS = 7, NAL_PPS = 8, NAL_AUD = 9 };

// The next NAL unit at or after `from` (after its start code 00 00 01 / 00 00 00 01): its type, *at its first byte,
// *len its length (up to the next start code or the end); -1 none.
int NalNext(const u8* d, int n, int from, int* at, int* len);

// The end of the access unit that starts at `from`: the start code of the next access unit delimiter (NAL 9) after
// it, else n. (The test streams are made with delimiters; the phone sends one unit a message.)
int AuEnd(const u8* d, int n, int from);

// avcC (codec_data) from the stream's SPS and PPS found in d: its length, 0 - no SPS or PPS, or cap too small.
int AvcConfig(const u8* d, int n, u8* out, int cap);

// An access unit as 4-byte-length-prefixed NAL units, without the delimiter, SPS and PPS (they are in avcC): its
// length, 0 - none left, -1 cap too small.
int AuToAvc(const u8* au, int n, u8* out, int cap);

#endif
