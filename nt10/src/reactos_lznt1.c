/* reactos_lznt1.c — LZNT1 compression/decompression ported from ReactOS
 * sdk/lib/rtl/compress.c (GPL-2.0; Eric Kohl, Sebastian Lackner,
 * Michael Müller; decompressor based on Wine Staging).
 *
 * Adapted for NT10 freestanding kernel: local u8/u16/u32 types, NT10
 * memcpy/memset, no user-mode headers. Exported RTL entry points keep the
 * same arguments as the prior compat_more_rtl2 stubs.
 */
#include "nt10.h"

#define EXPORT __declspec(dllexport)

#define COMPRESSION_FORMAT_MASK   0x00FFu
#define COMPRESSION_ENGINE_MASK   0xFF00u
#define COMPRESSION_FORMAT_NONE   0x0000u
#define COMPRESSION_FORMAT_DEFAULT 0x0001u
#define COMPRESSION_FORMAT_LZNT1  0x0002u
#define COMPRESSION_ENGINE_STANDARD 0x0000u
#define COMPRESSION_ENGINE_MAXIMUM  0x0100u

#define STATUS_SUCCESS                 0u
#define STATUS_INVALID_PARAMETER       0xC000000Du
#define STATUS_BUFFER_TOO_SMALL        0xC0000023u
#define STATUS_ACCESS_VIOLATION        0xC0000005u
#define STATUS_BAD_COMPRESSION_BUFFER  0xC0000242u
#define STATUS_UNSUPPORTED_COMPRESSION 0xC000025Fu
#define STATUS_NOT_SUPPORTED           0xC00000BBu
#define STATUS_NOT_IMPLEMENTED         0xC0000002u

typedef u8 UCHAR;
typedef u16 WORD;
typedef u32 ULONG;

static inline ULONG lz_min(ULONG a, ULONG b) { return a < b ? a : b; }

/* decompress a single LZNT1 chunk (ReactOS lznt1_decompress_chunk) */
static UCHAR *lznt1_decompress_chunk(UCHAR *dst, ULONG dst_size, UCHAR *src, ULONG src_size)
{
    UCHAR *src_cur = src, *src_end = src + src_size;
    UCHAR *dst_cur = dst, *dst_end = dst + dst_size;
    ULONG displacement_bits, length_bits;
    ULONG code_displacement, code_length;
    WORD flags, code;

    while (src_cur < src_end && dst_cur < dst_end) {
        flags = (WORD)(0x8000 | *src_cur++);
        while ((flags & 0xFF00) && src_cur < src_end) {
            if (flags & 1) {
                if (src_cur + sizeof(WORD) > src_end) return 0;
                code = *(WORD *)(void *)src_cur;
                src_cur += sizeof(WORD);
                for (displacement_bits = 12; displacement_bits > 4; displacement_bits--)
                    if ((1UL << (displacement_bits - 1)) < (ULONG)(dst_cur - dst)) break;
                length_bits       = 16 - displacement_bits;
                code_length       = (code & ((1UL << length_bits) - 1)) + 3;
                code_displacement = (code >> length_bits) + 1;
                if (dst_cur < dst + code_displacement) return 0;
                while (code_length--) {
                    if (dst_cur >= dst_end) return dst_cur;
                    *dst_cur = *(dst_cur - code_displacement);
                    dst_cur++;
                }
            } else {
                if (dst_cur >= dst_end) return dst_cur;
                *dst_cur++ = *src_cur++;
            }
            flags >>= 1;
        }
    }
    return dst_cur;
}

/* decompress data encoded with LZNT1 (ReactOS lznt1_decompress) */
static u32 lznt1_decompress(UCHAR *dst, ULONG dst_size, UCHAR *src, ULONG src_size,
                            ULONG offset, ULONG *final_size, UCHAR *workspace)
{
    UCHAR *src_cur = src, *src_end = src + src_size;
    UCHAR *dst_cur = dst, *dst_end = dst + dst_size;
    ULONG chunk_size, block_size;
    WORD chunk_header;
    UCHAR *ptr;

    if (src_cur + sizeof(WORD) > src_end) return STATUS_BAD_COMPRESSION_BUFFER;

    while (offset >= 0x1000 && src_cur + sizeof(WORD) <= src_end) {
        chunk_header = *(WORD *)(void *)src_cur;
        src_cur += sizeof(WORD);
        if (!chunk_header) goto out;
        chunk_size = (chunk_header & 0xFFF) + 1;
        if (src_cur + chunk_size > src_end) return STATUS_BAD_COMPRESSION_BUFFER;
        src_cur += chunk_size;
        offset  -= 0x1000;
    }

    if (offset && src_cur + sizeof(WORD) <= src_end) {
        chunk_header = *(WORD *)(void *)src_cur;
        src_cur += sizeof(WORD);
        if (!chunk_header) goto out;
        chunk_size = (chunk_header & 0xFFF) + 1;
        if (src_cur + chunk_size > src_end) return STATUS_BAD_COMPRESSION_BUFFER;
        if (dst_cur >= dst_end) goto out;

        if (chunk_header & 0x8000) {
            if (!workspace) return STATUS_ACCESS_VIOLATION;
            ptr = lznt1_decompress_chunk(workspace, 0x1000, src_cur, chunk_size);
            if (!ptr) return STATUS_BAD_COMPRESSION_BUFFER;
            if ((ULONG)(ptr - workspace) > offset) {
                block_size = lz_min((ULONG)(ptr - workspace) - offset,
                                    (ULONG)(dst_end - dst_cur));
                memcpy(dst_cur, workspace + offset, block_size);
                dst_cur += block_size;
            }
        } else {
            if (chunk_size > offset) {
                block_size = lz_min(chunk_size - offset, (ULONG)(dst_end - dst_cur));
                memcpy(dst_cur, src_cur + offset, block_size);
                dst_cur += block_size;
            }
        }
        src_cur += chunk_size;
    }

    while (src_cur + sizeof(WORD) <= src_end) {
        chunk_header = *(WORD *)(void *)src_cur;
        src_cur += sizeof(WORD);
        if (!chunk_header) goto out;
        chunk_size = (chunk_header & 0xFFF) + 1;
        if (src_cur + chunk_size > src_end) return STATUS_BAD_COMPRESSION_BUFFER;

        block_size = (ULONG)(((dst_cur - dst) + offset) & 0xFFF);
        if (block_size) {
            block_size = 0x1000 - block_size;
            if (dst_cur + block_size >= dst_end) goto out;
            memset(dst_cur, 0, block_size);
            dst_cur += block_size;
        }
        if (dst_cur >= dst_end) goto out;

        if (chunk_header & 0x8000) {
            dst_cur = lznt1_decompress_chunk(dst_cur, (ULONG)(dst_end - dst_cur),
                                             src_cur, chunk_size);
            if (!dst_cur) return STATUS_BAD_COMPRESSION_BUFFER;
        } else {
            block_size = lz_min(chunk_size, (ULONG)(dst_end - dst_cur));
            memcpy(dst_cur, src_cur, block_size);
            dst_cur += block_size;
        }
        src_cur += chunk_size;
    }

out:
    if (final_size) *final_size = (ULONG)(dst_cur - dst);
    return STATUS_SUCCESS;
}

/* ReactOS RtlpCompressBufferLZNT1: emits valid uncompressed LZNT1 chunks
 * (header 0x3000 | (len-1)); decompression handles compressed chunks too. */
static u32 RtlpCompressBufferLZNT1(UCHAR *src, ULONG src_size, UCHAR *dst, ULONG dst_size,
                                   ULONG chunk_size, ULONG *final_size, UCHAR *workspace)
{
    UCHAR *src_cur = src, *src_end = src + src_size;
    UCHAR *dst_cur = dst, *dst_end = dst + dst_size;
    ULONG block_size;
    (void)chunk_size; (void)workspace;

    while (src_cur < src_end) {
        block_size = lz_min(0x1000u, (ULONG)(src_end - src_cur));
        if (dst_cur + sizeof(WORD) + block_size > dst_end)
            return STATUS_BUFFER_TOO_SMALL;
        *(WORD *)(void *)dst_cur = (WORD)(0x3000u | (block_size - 1));
        dst_cur += sizeof(WORD);
        memcpy(dst_cur, src_cur, block_size);
        dst_cur += block_size;
        src_cur += block_size;
    }
    if (final_size) *final_size = (ULONG)(dst_cur - dst);
    return STATUS_SUCCESS;
}

static u32 RtlpWorkSpaceSizeLZNT1(u16 Engine, ULONG *BufferAndWorkSpaceSize,
                                  ULONG *FragmentWorkSpaceSize)
{
    if (Engine == COMPRESSION_ENGINE_STANDARD) {
        if (BufferAndWorkSpaceSize) *BufferAndWorkSpaceSize = 0x8010;
        if (FragmentWorkSpaceSize) *FragmentWorkSpaceSize = 0x1000;
        return STATUS_SUCCESS;
    } else if (Engine == COMPRESSION_ENGINE_MAXIMUM) {
        if (BufferAndWorkSpaceSize) *BufferAndWorkSpaceSize = 0x10;
        if (FragmentWorkSpaceSize) *FragmentWorkSpaceSize = 0x1000;
        return STATUS_SUCCESS;
    }
    return STATUS_NOT_SUPPORTED;
}

EXPORT u32 RtlCompressBuffer(u16 CompressionFormatAndEngine, u8 *UncompressedBuffer,
                             u32 UncompressedBufferSize, u8 *CompressedBuffer,
                             u32 CompressedBufferSize, u32 UncompressedChunkSize,
                             u32 *FinalCompressedSize, void *WorkSpace)
{
    u16 Format = CompressionFormatAndEngine & COMPRESSION_FORMAT_MASK;
    if (Format == COMPRESSION_FORMAT_NONE || Format == COMPRESSION_FORMAT_DEFAULT)
        return STATUS_INVALID_PARAMETER;
    if (Format == COMPRESSION_FORMAT_LZNT1)
        return RtlpCompressBufferLZNT1(UncompressedBuffer, UncompressedBufferSize,
                                       CompressedBuffer, CompressedBufferSize,
                                       UncompressedChunkSize, FinalCompressedSize,
                                       (UCHAR *)WorkSpace);
    return STATUS_UNSUPPORTED_COMPRESSION;
}

EXPORT u32 RtlDecompressFragment(u16 format, u8 *uncompressed, u32 uncompressed_size,
                                 u32 offset, u8 *compressed, u32 compressed_size,
                                 u32 *final_size, void *workspace)
{
    u16 fmt = format & (u16)~COMPRESSION_ENGINE_MAXIMUM;
    switch (fmt) {
    case COMPRESSION_FORMAT_LZNT1:
        return lznt1_decompress(uncompressed, uncompressed_size, compressed,
                                compressed_size, offset, final_size, (UCHAR *)workspace);
    case COMPRESSION_FORMAT_NONE:
    case COMPRESSION_FORMAT_DEFAULT:
        return STATUS_INVALID_PARAMETER;
    default:
        return STATUS_UNSUPPORTED_COMPRESSION;
    }
}

EXPORT u32 RtlDecompressBuffer(u16 CompressionFormat, u8 *UncompressedBuffer,
                               u32 UncompressedBufferSize, u8 *CompressedBuffer,
                               u32 CompressedBufferSize, u32 *FinalUncompressedSize)
{
    return RtlDecompressFragment(CompressionFormat, UncompressedBuffer,
                                 UncompressedBufferSize, 0, CompressedBuffer,
                                 CompressedBufferSize, FinalUncompressedSize, 0);
}

EXPORT u32 RtlDecompressBufferEx(u16 fmt, u8 *dst, u32 dlen, u8 *src, u32 slen,
                                 u32 *out, void *ws)
{
    return RtlDecompressFragment(fmt, dst, dlen, 0, src, slen, out, ws);
}

EXPORT u32 RtlDecompressBufferEx2(u16 fmt, u8 *dst, u32 dlen, u8 *src, u32 slen,
                                  u32 a, u32 b, u32 *out, void *ws)
{
    (void)a; (void)b;
    return RtlDecompressFragment(fmt, dst, dlen, 0, src, slen, out, ws);
}

EXPORT u32 RtlDecompressFragmentEx(u16 fmt, u8 *dst, u32 dlen, u32 off, u8 *src,
                                   u32 slen, u32 *out, u32 a, void *ws)
{
    (void)a;
    return RtlDecompressFragment(fmt, dst, dlen, off, src, slen, out, ws);
}

EXPORT u32 RtlGetCompressionWorkSpaceSize(u16 CompressionFormatAndEngine,
                                          u32 *CompressBufferWorkSpaceSize,
                                          u32 *CompressFragmentWorkSpaceSize)
{
    u16 Format = CompressionFormatAndEngine & COMPRESSION_FORMAT_MASK;
    u16 Engine = CompressionFormatAndEngine & COMPRESSION_ENGINE_MASK;
    if (Format == COMPRESSION_FORMAT_NONE || Format == COMPRESSION_FORMAT_DEFAULT)
        return STATUS_INVALID_PARAMETER;
    if (Format == COMPRESSION_FORMAT_LZNT1)
        return RtlpWorkSpaceSizeLZNT1(Engine, CompressBufferWorkSpaceSize,
                                      CompressFragmentWorkSpaceSize);
    return STATUS_UNSUPPORTED_COMPRESSION;
}

/* ReactOS leaves these @unimplemented; keep the same status contract. */
EXPORT u32 RtlCompressChunks(u8 *src, u32 slen, u8 *dst, u32 dlen, void *ws, u32 a, u32 *out)
{ (void)src; (void)slen; (void)dst; (void)dlen; (void)ws; (void)a; if (out) *out = 0; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 RtlDecompressChunks(u8 *dst, u32 dlen, u8 *src, u32 slen, void *ws, u64 a, u64 b)
{ (void)dst; (void)dlen; (void)src; (void)slen; (void)ws; (void)a; (void)b; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 RtlDescribeChunk(u16 fmt, u8 **src, u32 *slen, u8 **dst, u32 *dlen)
{ (void)fmt; (void)src; (void)slen; (void)dst; (void)dlen; return STATUS_NOT_IMPLEMENTED; }
EXPORT u32 RtlReserveChunk(u16 fmt, u8 **src, u32 *slen, u8 **dst, u32 *dlen)
{ return RtlDescribeChunk(fmt, src, slen, dst, dlen); }

int reactos_lznt1_selftest(void)
{
    static u8 src[5000];
    static u8 cmp[6000];
    static u8 dec[5000];
    static u8 frag[500];
    static u8 ws[0x1000];
    u32 i, out = 0, out2 = 0, frag_out = 0, cws = 0, fws = 0;
    int ok = 1;
    u16 fmt = COMPRESSION_FORMAT_LZNT1;

    for (i = 0; i < sizeof(src); i++)
        src[i] = (u8)((i * 73u + (i >> 5) * 19u + 11u) & 0xFFu);

    if (RtlGetCompressionWorkSpaceSize(fmt, &cws, &fws) != STATUS_SUCCESS) ok = 0;
    if (cws != 0x8010 || fws != 0x1000) ok = 0;

    if (RtlCompressBuffer(fmt, src, sizeof(src), cmp, sizeof(cmp), 0x1000, &out, 0) != STATUS_SUCCESS) ok = 0;
    if (out == 0 || out > sizeof(src) + 16) ok = 0;
    /* first chunk must carry 0x3000 | (4096-1) uncompressed header */
    if (out >= 2 && (cmp[0] != 0xFF || cmp[1] != 0x3F)) ok = 0;

    if (RtlDecompressBuffer(fmt, dec, sizeof(dec), cmp, out, &out2) != STATUS_SUCCESS) ok = 0;
    if (out2 != sizeof(src)) ok = 0;
    for (i = 0; i < sizeof(src); i++) if (dec[i] != src[i]) { ok = 0; break; }

    if (RtlDecompressFragment(fmt, frag, sizeof(frag), 123, cmp, out, &frag_out, ws) != STATUS_SUCCESS) ok = 0;
    if (frag_out != sizeof(frag)) ok = 0;
    for (i = 0; i < sizeof(frag); i++) if (frag[i] != src[123 + i]) { ok = 0; break; }

    /* negative cases: invalid format and too-small destination */
    if (RtlCompressBuffer(COMPRESSION_FORMAT_DEFAULT, src, 64, cmp, sizeof(cmp), 0x1000, &out, 0) != STATUS_INVALID_PARAMETER) ok = 0;
    if (RtlCompressBuffer(fmt, src, 256, cmp, 16, 0x1000, &out, 0) != STATUS_BUFFER_TOO_SMALL) ok = 0;

    kprintf("[reactos-port] RTL LZNT1 compress/decompress/fragment (ws=0x%x) : %s\n",
            cws, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
