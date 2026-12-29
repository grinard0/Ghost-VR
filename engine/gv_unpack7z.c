/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A 7z archive unpacked as it is read, in gv-tool's own process (verb "unpack7z").
 *
 * PS5 React's Archives.extract runs in the app and shares its one heap, so it refuses an archive whose decoder windows
 * add up to more than 64 MiB (native/shared/archive_preflight.cpp, "This archive needs more memory to extract than the
 * console app can use."). 7-Zip's ultra setting packs with a 64 MiB LZMA2 dictionary and puts a Windows program's code
 * through BCJ2, whose two LZMA streams and range stream come on top. OptiScaler's own release (0.9.5) is packed that
 * way, so the upscaler add-on never got its files (report 769: the refusal five times).
 *   gv-tool is a payload, a process of its own outside the app's heap. This decodes each solid folder as a chain of
 * pulls: the packed streams read from the file a buffer at a time, LZMA and LZMA2 into a ring the size of their
 * dictionary (or of what they unpack, when that is less), a branch filter or BCJ2 over them, and the folder's bytes
 * straight into its files in order. It holds the dictionaries and a few MiB of buffers, never a folder's whole output
 * (the C SDK's own 7zDec.c decodes a solid folder into one buffer: 294 MB for OptiScaler). The folder layouts are the
 * ones 7zDec.c accepts: one coder (copy, LZMA, LZMA2), a filter over one (BCJ, ARM64, ARM, ARMT, PPC, SPARC, IA64,
 * RISC-V, Delta), and BCJ2 over three. Every file's CRC is checked as it is written, and a file is written as .part
 * and renamed in whole. The 7z parsing and the decoders are 7-Zip's own C code (third_party/lzma, 7-Zip 26.06,
 * public domain).
 */
#include "gv_unpack7z.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "lzma/7z.h"
#include "lzma/7zCrc.h"
#include "lzma/Bcj2.h"
#include "lzma/Bra.h"
#include "lzma/CpuArch.h"
#include "lzma/Delta.h"
#include "lzma/Lzma2Dec.h"
#include "lzma/LzmaDec.h"

// 7z's method ids (7zDec.c)
#define K_COPY 0
#define K_DELTA 3
#define K_ARM64 0xa
#define K_RISCV 0xb
#define K_LZMA2 0x21
#define K_LZMA 0x30101
#define K_BCJ 0x3030103
#define K_BCJ2 0x303011B
#define K_PPC 0x3030205
#define K_IA64 0x3030401
#define K_ARM 0x3030501
#define K_ARMT 0x3030701
#define K_SPARC 0x3030805
#define K_AES 0x6F10701

// What each stream reads or holds at a time. The tests make them tiny (GV_UNPACK7Z_SMALL) so every edge is crossed.
static size_t pack_buffer = 1 << 20, side_buffer = 1 << 16, filter_buffer = 1 << 20, out_buffer = 1 << 20;

static char *why;
static size_t why_size;

static int bad(const char *format, ...) {
  if (why[0]) return -1;   // the first reason is the one that counts
  va_list list;
  va_start(list, format);
  vsnprintf(why, why_size, format, list);
  va_end(list);
  return -1;
}

// --- memory, counted: the answer says how much it took ---------------------------------------------------------

typedef union { size_t size; max_align_t align; } Head;
static unsigned long long held, most, wanted;

static void *take(ISzAllocPtr p, size_t size) {
  (void)p;
  if (size > SIZE_MAX - sizeof(Head)) return NULL;
  Head *head = malloc(sizeof(Head) + size);
  if (!head) { wanted = held + size; return NULL; }
  head->size = size;
  held += size;
  if (held > most) most = held;
  return head + 1;
}

static void give(ISzAllocPtr p, void *address) {
  (void)p;
  if (!address) return;
  Head *head = (Head *)address - 1;
  held -= head->size;
  free(head);
}

static const ISzAlloc counted = {take, give};
#define TAKE(size) take(&counted, (size))
#define GIVE(address) give(&counted, (address))

// --- the archive file ------------------------------------------------------------------------------------------

typedef struct { ISeekInStream vt; int fd; } FileIn;

static SRes file_read(ISeekInStreamPtr pp, void *buf, size_t *size) {
  const FileIn *p = (const FileIn *)(const void *)pp;
  ssize_t count;
  do count = read(p->fd, buf, *size); while (count < 0 && errno == EINTR);
  if (count < 0) { *size = 0; return SZ_ERROR_READ; }
  *size = (size_t)count;
  return SZ_OK;
}

static SRes file_seek(ISeekInStreamPtr pp, Int64 *pos, ESzSeek origin) {
  const FileIn *p = (const FileIn *)(const void *)pp;
  const off_t at = lseek(p->fd, (off_t)*pos, origin == SZ_SEEK_SET ? SEEK_SET : origin == SZ_SEEK_CUR ? SEEK_CUR : SEEK_END);
  if (at < 0) return SZ_ERROR_READ;
  *pos = at;
  return SZ_OK;
}

// One packed stream, read from its place in the file.
typedef struct { int fd; UInt64 at, end; Byte *buf; size_t cap, pos, have; } Pack;

static SRes pack_more(Pack *p) {
  p->pos = p->have = 0;
  const UInt64 left = p->end - p->at;
  const size_t want = left < p->cap ? (size_t)left : p->cap;
  if (!want) return SZ_OK;
  ssize_t count;
  do count = pread(p->fd, p->buf, want, (off_t)p->at); while (count < 0 && errno == EINTR);
  if (count <= 0) return count < 0 ? SZ_ERROR_READ : SZ_ERROR_INPUT_EOF;   // the file is shorter than its header says
  p->have = (size_t)count;
  p->at += (UInt64)count;
  return SZ_OK;
}

// --- streams that give bytes when pulled -------------------------------------------------------------------------

enum { S_PACK, S_LZMA, S_LZMA2, S_FILTER, S_BCJ2 };

typedef struct Src Src;
struct Src {
  int kind;
  UInt64 left;                  // what it still gives (S_LZMA, S_LZMA2, S_BCJ2)
  Pack pack;                    // S_PACK, S_LZMA, S_LZMA2
  CLzmaDec lzma;                // S_LZMA
  CLzma2Dec lzma2;              // S_LZMA2
  SizeT from;                   // decoded, not given yet: dic[from, dicPos)
  Src *inner;                   // S_FILTER: what it converts
  UInt32 method, pc, x86;
  unsigned delta;
  Byte delta_state[DELTA_STATE_SIZE];
  Byte *buf;                    // S_FILTER: [at, conv) converted, [conv, have) waiting for the next bytes
  size_t cap, at, conv, have;
  int ended;
  Src *in[BCJ2_NUM_STREAMS];    // S_BCJ2: main, call, jump, range coder
  CBcj2Dec bcj2;
  Byte *ibuf[BCJ2_NUM_STREAMS], *obuf;
  size_t icap[BCJ2_NUM_STREAMS], extra[BCJ2_NUM_STREAMS], ocap, oat, ohave;
};

static CLzmaDec *dec_of(Src *s) { return s->kind == S_LZMA2 ? &s->lzma2.decoder : &s->lzma; }

static SRes src_read(Src *s, Byte *out, size_t want, size_t *got);

static size_t convert(Src *s, Byte *data, size_t size) {
  Byte *end;
  switch (s->method) {
    case K_DELTA: Delta_Decode(s->delta_state, s->delta, data, size); return size;
    case K_BCJ: end = z7_BranchConvSt_X86_Dec(data, size, s->pc, &s->x86); break;
    case K_ARM64: end = Z7_BRANCH_CONV_DEC(ARM64)(data, size, s->pc); break;
    case K_RISCV: end = Z7_BRANCH_CONV_DEC(RISCV)(data, size, s->pc); break;
    case K_PPC: end = Z7_BRANCH_CONV_DEC(PPC)(data, size, s->pc); break;
    case K_IA64: end = Z7_BRANCH_CONV_DEC(IA64)(data, size, s->pc); break;
    case K_SPARC: end = Z7_BRANCH_CONV_DEC(SPARC)(data, size, s->pc); break;
    case K_ARM: end = Z7_BRANCH_CONV_DEC(ARM)(data, size, s->pc); break;
    case K_ARMT: end = Z7_BRANCH_CONV_DEC(ARMT)(data, size, s->pc); break;
    default: return 0;
  }
  const size_t done = (size_t)(end - data);
  s->pc += (UInt32)done;
  return done;
}

// A stream of BCJ2 wants more: what it hasn't read moves to the front, and new bytes come after it. CALL and JUMP are
// read in whole 4-byte words; the 1 to 3 bytes past the last word wait (extra) right after it.
static SRes bcj2_refill(Src *s, unsigned k) {
  const Byte *from = s->bcj2.bufs[k];
  const size_t before = (size_t)(s->bcj2.lims[k] - from), keep = before + s->extra[k];
  memmove(s->ibuf[k], from, keep);
  size_t total = keep;
  for (;;) {
    size_t count;
    RINOK(src_read(s->in[k], s->ibuf[k] + total, s->icap[k] - total, &count))
    total += count;
    if (!count || !BCJ2_IS_32BIT_STREAM(k) || total >= 4) break;
  }
  size_t usable = total;
  s->extra[k] = 0;
  if (BCJ2_IS_32BIT_STREAM(k)) { s->extra[k] = total & 3; usable = total - s->extra[k]; }
  if (usable <= before) return SZ_ERROR_DATA;   // it needs more and there is none: the stream ended early
  s->bcj2.bufs[k] = s->ibuf[k];
  s->bcj2.lims[k] = s->ibuf[k] + usable;
  return SZ_OK;
}

// Up to `want` bytes, at least one unless the stream has ended (*got 0).
static SRes src_read(Src *s, Byte *out, size_t want, size_t *got) {
  *got = 0;
  if (!want) return SZ_OK;
  switch (s->kind) {
    case S_PACK: {
      if (s->pack.pos == s->pack.have) {
        RINOK(pack_more(&s->pack))
        if (!s->pack.have) return SZ_OK;
      }
      const size_t count = want < s->pack.have - s->pack.pos ? want : s->pack.have - s->pack.pos;
      memcpy(out, s->pack.buf + s->pack.pos, count);
      s->pack.pos += count;
      *got = count;
      return SZ_OK;
    }
    case S_LZMA:
    case S_LZMA2: {
      CLzmaDec *d = dec_of(s);
      for (;;) {
        if (s->from < d->dicPos) {
          const size_t count = want < d->dicPos - s->from ? want : d->dicPos - s->from;
          memcpy(out, d->dic + s->from, count);
          s->from += count;
          *got = count;
          return SZ_OK;
        }
        if (!s->left) return SZ_OK;
        if (d->dicPos == d->dicBufSize) d->dicPos = s->from = 0;   // the ring starts over; all of it was given
        if (s->pack.pos == s->pack.have) RINOK(pack_more(&s->pack))
        SizeT in = s->pack.have - s->pack.pos, room = d->dicBufSize - d->dicPos;
        if (room > s->left) room = (SizeT)s->left;
        const SizeT start = d->dicPos;
        ELzmaStatus status;
        const SRes res = s->kind == S_LZMA2
            ? Lzma2Dec_DecodeToDic(&s->lzma2, start + room, s->pack.buf + s->pack.pos, &in, LZMA_FINISH_ANY, &status)
            : LzmaDec_DecodeToDic(&s->lzma, start + room, s->pack.buf + s->pack.pos, &in, LZMA_FINISH_ANY, &status);
        if (res != SZ_OK) return res;
        s->pack.pos += in;
        const SizeT made = d->dicPos - start;
        s->left -= made;
        if (!made && !in) return SZ_ERROR_DATA;   // it ended before its size, or its input ran out
      }
    }
    case S_FILTER:
      for (;;) {
        if (s->at < s->conv) {
          const size_t count = want < s->conv - s->at ? want : s->conv - s->at;
          memcpy(out, s->buf + s->at, count);
          s->at += count;
          *got = count;
          return SZ_OK;
        }
        const size_t rest = s->have - s->conv;
        memmove(s->buf, s->buf + s->conv, rest);
        s->have = rest;
        s->at = s->conv = 0;
        if (s->ended) {   // the last few bytes, too short to hold an instruction, stay as they are
          if (!rest) return SZ_OK;
          s->conv = rest;
          continue;
        }
        size_t count;
        RINOK(src_read(s->inner, s->buf + s->have, s->cap - s->have, &count))
        if (!count) { s->ended = 1; continue; }
        s->have += count;
        s->conv = convert(s, s->buf, s->have);
        if (!s->conv && s->have == s->cap) return SZ_ERROR_DATA;
      }
    case S_BCJ2:
      for (;;) {
        if (s->oat < s->ohave) {
          const size_t count = want < s->ohave - s->oat ? want : s->ohave - s->oat;
          memcpy(out, s->obuf + s->oat, count);
          s->oat += count;
          *got = count;
          return SZ_OK;
        }
        if (!s->left) return SZ_OK;
        s->oat = s->ohave = 0;
        s->bcj2.dest = s->obuf;
        s->bcj2.destLim = s->obuf + (s->left < s->ocap ? (size_t)s->left : s->ocap);
        for (;;) {
          if (Bcj2Dec_Decode(&s->bcj2) != SZ_OK) return SZ_ERROR_DATA;
          if (s->bcj2.dest == s->bcj2.destLim) break;
          if (s->bcj2.state >= BCJ2_NUM_STREAMS) return SZ_ERROR_DATA;
          RINOK(bcj2_refill(s, s->bcj2.state))
        }
        s->ohave = (size_t)(s->bcj2.dest - s->obuf);
        s->left -= s->ohave;
      }
  }
  return SZ_ERROR_FAIL;
}

// Fills `want` unless the stream ends first.
static SRes pull(Src *s, Byte *out, size_t want, size_t *got) {
  *got = 0;
  while (*got < want) {
    size_t count;
    RINOK(src_read(s, out + *got, want - *got, &count))
    if (!count) break;
    *got += count;
  }
  return SZ_OK;
}

// --- a folder's chain ---------------------------------------------------------------------------------------------

typedef struct { Src s[5]; int used; Src *top; } Chain;

static void close_src(Src *s) {
  GIVE(s->pack.buf);
  if (s->kind == S_LZMA || s->kind == S_LZMA2) {
    GIVE(dec_of(s)->dic);
    dec_of(s)->dic = NULL;
    LzmaDec_FreeProbs(dec_of(s), &counted);
  }
  GIVE(s->buf);
  for (unsigned k = 0; k < BCJ2_NUM_STREAMS; k++) GIVE(s->ibuf[k]);
  GIVE(s->obuf);
  memset(s, 0, sizeof *s);
}

static void close_chain(Chain *c) {
  for (int i = 0; i < c->used; i++) close_src(&c->s[i]);
  c->used = 0;
  c->top = NULL;
}

static Src *new_src(Chain *c) {
  Src *s = &c->s[c->used++];
  memset(s, 0, sizeof *s);
  return s;
}

static UInt32 lzma2_dictionary(Byte prop) {
  return prop >= 40 ? 0xFFFFFFFF : ((UInt32)2 | (prop & 1)) << (prop / 2 + 11);
}

// A coder that reads a packed stream: copy, LZMA or LZMA2.
static SRes open_coder(Chain *c, int fd, UInt64 offset, UInt64 size, const CSzCoderInfo *coder, const Byte *props,
                       UInt64 unpack, size_t buffer, Src **out) {
  Src *s = *out = new_src(c);
  s->left = unpack;
  s->pack = (Pack){fd, offset, offset + size, NULL, buffer, 0, 0};
  props += coder->PropsOffset;
  UInt64 dictionary = 0;
  if (coder->MethodID == K_COPY) {
    if (size != unpack) return SZ_ERROR_DATA;
    s->kind = S_PACK;
  } else if (coder->MethodID == K_LZMA) {
    s->kind = S_LZMA;
    LzmaDec_Construct(&s->lzma);
    RINOK(LzmaDec_AllocateProbs(&s->lzma, props, coder->PropsSize, &counted))
    dictionary = s->lzma.prop.dicSize;
  } else if (coder->MethodID == K_LZMA2) {
    if (coder->PropsSize != 1) return SZ_ERROR_UNSUPPORTED;
    s->kind = S_LZMA2;
    Lzma2Dec_Construct(&s->lzma2);
    RINOK(Lzma2Dec_AllocateProbs(&s->lzma2, props[0], &counted))
    dictionary = lzma2_dictionary(props[0]);
  } else {
    return SZ_ERROR_UNSUPPORTED;
  }
  if (!(s->pack.buf = TAKE(buffer))) return SZ_ERROR_MEM;
  if (s->kind == S_PACK) return SZ_OK;
  // Its ring: the dictionary, or all it unpacks when that is less (then the ring never wraps), as 7zDec.c's own does
  UInt64 ring = dictionary < unpack ? dictionary : unpack;
  if (ring < 1) ring = 1;
  if (ring > SIZE_MAX) return SZ_ERROR_MEM;
  CLzmaDec *d = dec_of(s);
  if (!(d->dic = TAKE((size_t)ring))) return SZ_ERROR_MEM;
  d->dicBufSize = (SizeT)ring;
  if (s->kind == S_LZMA2) Lzma2Dec_Init(&s->lzma2); else LzmaDec_Init(&s->lzma);
  return SZ_OK;
}

static SRes open_filter(Chain *c, Src *inner, const CSzCoderInfo *coder, const Byte *props, Src **out) {
  Src *s = *out = new_src(c);
  s->kind = S_FILTER;
  s->inner = inner;
  s->method = (UInt32)coder->MethodID;
  props += coder->PropsOffset;
  switch (s->method) {
    case K_DELTA:
      if (coder->PropsSize != 1) return SZ_ERROR_UNSUPPORTED;
      s->delta = (unsigned)props[0] + 1;
      Delta_Init(s->delta_state);
      break;
    case K_ARM64:
    case K_RISCV:
      if (coder->PropsSize == 4) s->pc = GetUi32(props);
      else if (coder->PropsSize) return SZ_ERROR_UNSUPPORTED;
      if (s->pc & (s->method == K_ARM64 ? 3 : 1)) return SZ_ERROR_UNSUPPORTED;
      break;
    case K_BCJ: case K_PPC: case K_IA64: case K_SPARC: case K_ARM: case K_ARMT:
      if (coder->PropsSize) return SZ_ERROR_UNSUPPORTED;
      s->x86 = Z7_BRANCH_CONV_ST_X86_STATE_INIT_VAL;
      break;
    default:
      return SZ_ERROR_UNSUPPORTED;
  }
  s->cap = filter_buffer;
  return (s->buf = TAKE(s->cap)) ? SZ_OK : SZ_ERROR_MEM;
}

static const char *method_name(UInt32 id) {
  switch (id) {
    case 0x30401: return "PPMd";
    case 0x40108: return "Deflate";
    case 0x40109: return "Deflate64";
    case 0x40202: return "BZip2";
    case 0x4F71101: return "Zstandard";
    case 0x4F71104: return "LZ4";
    case 0x4F71102: return "Brotli";
    default: return NULL;
  }
}

// The decoders for folder f, from the layouts 7zDec.c's CheckSupportedFolder accepts.
static int open_folder(Chain *c, const CSzArEx *db, UInt32 f, int fd) {
  const CSzAr *ar = &db->db;
  const Byte *data = ar->CodersData + ar->FoCodersOffsets[f];
  CSzData sd = {data, ar->FoCodersOffsets[f + 1] - ar->FoCodersOffsets[f]};
  CSzFolder folder;
  if (SzGetNextFolderItem(&folder, &sd) != SZ_OK || folder.UnpackStream != ar->FoToMainUnpackSizeIndex[f])
    return bad("This archive is damaged (block %u)", f);
  for (UInt32 i = 0; i < folder.NumCoders; i++) {
    const UInt32 id = (UInt32)folder.Coders[i].MethodID;
    if (id == K_AES) return bad("This archive has a password, which Ghost VR can’t unpack");
    const char *name = method_name(id);
    if (name) return bad("This 7z is packed with %s, which Ghost VR’s tool can’t unpack yet", name);
  }
  const UInt64 *unpack = ar->CoderUnpackSizes + ar->FoToCoderUnpackSizes[f];
  const UInt64 *at = ar->PackPositions + ar->FoStartPackStreamIndex[f];
  const UInt64 base = db->dataPos;
#define PACK(i) base + at[i], at[(i) + 1] - at[i]
  const CSzCoderInfo *coder = folder.Coders;
  SRes res = SZ_ERROR_UNSUPPORTED;
  Src *top = NULL;
  if (folder.NumCoders == 1 && folder.NumPackStreams == 1 && folder.PackStreams[0] == 0 && !folder.NumBonds
      && coder[0].NumStreams == 1) {
    res = open_coder(c, fd, PACK(0), &coder[0], data, unpack[0], pack_buffer, &top);
  } else if (folder.NumCoders == 2 && folder.NumPackStreams == 1 && folder.PackStreams[0] == 0 && folder.NumBonds == 1
             && folder.Bonds[0].InIndex == 1 && folder.Bonds[0].OutIndex == 0 && coder[0].NumStreams == 1
             && coder[1].NumStreams == 1) {
    Src *inner;
    res = unpack[0] != unpack[1] ? SZ_ERROR_DATA : open_coder(c, fd, PACK(0), &coder[0], data, unpack[0], pack_buffer, &inner);
    if (res == SZ_OK) res = open_filter(c, inner, &coder[1], data, &top);
  } else if (folder.NumCoders == 4 && coder[3].MethodID == K_BCJ2 && coder[3].NumStreams == 4 && coder[0].NumStreams == 1
             && coder[1].NumStreams == 1 && coder[2].NumStreams == 1 && folder.NumPackStreams == 4
             && folder.PackStreams[0] == 2 && folder.PackStreams[1] == 6 && folder.PackStreams[2] == 1
             && folder.PackStreams[3] == 0 && folder.NumBonds == 3
             && folder.Bonds[0].InIndex == 5 && folder.Bonds[0].OutIndex == 0
             && folder.Bonds[1].InIndex == 4 && folder.Bonds[1].OutIndex == 1
             && folder.Bonds[2].InIndex == 3 && folder.Bonds[2].OutIndex == 2) {
    // coder 2 is the main stream (packed stream 0), 1 the CALL words (2), 0 the JUMP words (3); the range coder's
    // bytes are packed stream 1 as they are
    Src *jump, *call, *main_stream, *rc;
    if ((unpack[0] & 3) || (unpack[1] & 3) || unpack[0] + unpack[1] + unpack[2] != unpack[3]) return bad("This archive is damaged (block %u)", f);
    res = open_coder(c, fd, PACK(3), &coder[0], data, unpack[0], side_buffer, &jump);
    if (res == SZ_OK) res = open_coder(c, fd, PACK(2), &coder[1], data, unpack[1], side_buffer, &call);
    if (res == SZ_OK) res = open_coder(c, fd, PACK(0), &coder[2], data, unpack[2], pack_buffer, &main_stream);
    if (res == SZ_OK) {
      const CSzCoderInfo copy = {0, K_COPY, 1, 0};
      res = open_coder(c, fd, PACK(1), &copy, data, at[2] - at[1], side_buffer, &rc);
    }
    if (res == SZ_OK) {
      Src *s = top = new_src(c);
      s->kind = S_BCJ2;
      s->left = unpack[3];
      Src *in[BCJ2_NUM_STREAMS] = {main_stream, call, jump, rc};
      Bcj2Dec_Init(&s->bcj2);
      for (unsigned k = 0; k < BCJ2_NUM_STREAMS; k++) {
        s->in[k] = in[k];
        s->icap[k] = k == BCJ2_STREAM_MAIN ? pack_buffer : side_buffer;
        if (!(s->ibuf[k] = TAKE(s->icap[k]))) { res = SZ_ERROR_MEM; break; }
        s->bcj2.bufs[k] = s->bcj2.lims[k] = s->ibuf[k];
      }
      s->ocap = out_buffer;
      if (res == SZ_OK && !(s->obuf = TAKE(s->ocap))) res = SZ_ERROR_MEM;
    }
  }
#undef PACK
  if (res == SZ_ERROR_MEM)
    return bad("This archive needs %llu MiB to unpack, and the console gave Ghost VR’s tool %llu MiB",
               (wanted + (1 << 20) - 1) >> 20, held >> 20);
  if (res == SZ_ERROR_UNSUPPORTED) return bad("This 7z is packed in a way Ghost VR’s tool can’t unpack (block %u)", f);
  if (res != SZ_OK) return bad("This archive is damaged (block %u)", f);
  if (!top || SzAr_GetFolderUnpackSize(ar, f) != unpack[folder.UnpackStream]) return bad("This archive is damaged (block %u)", f);
  c->top = top;
  return 0;
}

// --- names and files ----------------------------------------------------------------------------------------------

// The file's name as UTF-8, '\' as '/', or -1 when it would leave the folder (absolute, or a "..").
static int name_of(const CSzArEx *db, size_t i, UInt16 **wide, size_t *wide_cap, char *out, size_t cap) {
  const size_t length = SzArEx_GetFileNameUtf16(db, i, NULL);
  if (length > *wide_cap) {
    GIVE(*wide);
    if (!(*wide = TAKE(length * sizeof(UInt16)))) return -2;
    *wide_cap = length;
  }
  SzArEx_GetFileNameUtf16(db, i, *wide);
  const UInt16 *w = *wide;
  size_t o = 0;
  for (size_t k = 0; w[k]; k++) {
    UInt32 ch = w[k];
    if (ch >= 0xD800 && ch < 0xDC00 && w[k + 1] >= 0xDC00 && w[k + 1] < 0xE000) ch = 0x10000 + ((ch - 0xD800) << 10) + (w[++k] - 0xDC00);
    if (ch == '\\') ch = '/';
    unsigned char bytes[4];
    size_t n;
    if (ch < 0x80) { bytes[0] = (unsigned char)ch; n = 1; }
    else if (ch < 0x800) { bytes[0] = 0xC0 | ch >> 6; bytes[1] = 0x80 | (ch & 0x3F); n = 2; }
    else if (ch < 0x10000) { bytes[0] = 0xE0 | ch >> 12; bytes[1] = 0x80 | (ch >> 6 & 0x3F); bytes[2] = 0x80 | (ch & 0x3F); n = 3; }
    else { bytes[0] = 0xF0 | ch >> 18; bytes[1] = 0x80 | (ch >> 12 & 0x3F); bytes[2] = 0x80 | (ch >> 6 & 0x3F); bytes[3] = 0x80 | (ch & 0x3F); n = 4; }
    if (o + n + 1 > cap) return -1;
    memcpy(out + o, bytes, n);
    o += n;
  }
  out[o] = 0;
  if (!o || out[0] == '/') return -1;
  for (const char *part = out; part;) {
    const char *slash = strchr(part, '/');
    const size_t n = slash ? (size_t)(slash - part) : strlen(part);
    if (n == 2 && part[0] == '.' && part[1] == '.') return -1;
    part = slash ? slash + 1 : NULL;
  }
  return 0;
}

static const GvUnpack7zHow *how;

// Every folder on the way to `path`, open to everyone as gv-tool makes its others.
static int make_folders(char *path, int last) {
  for (char *slash = path + 1;; slash++) {
    slash = strchr(slash, '/');
    if (!slash && !last) return 0;
    if (slash) *slash = 0;
    int status = 0;
    struct stat info;
    if (stat(path, &info) == 0) { if (!S_ISDIR(info.st_mode)) { errno = ENOTDIR; status = -1; } }   // left as it is
    else if (how->make_folder(path, 0777) == 0) chmod(path, 0777);
    else if (errno != EEXIST) status = -1;
    if (slash) *slash = '/';
    if (status) return bad("%s: %s", path, strerror(errno));
    if (!slash) return 0;
  }
}

static int write_all(int fd, const Byte *data, size_t size) {
  while (size) {
    const ssize_t count = write(fd, data, size);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) return -1;
    data += count;
    size -= (size_t)count;
  }
  return 0;
}

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec / 1e9;
}

static unsigned long long written, total_bytes;
static double said;

static void tell(int last) {
  if (!how->progress) return;
  const double t = now();
  if (!last && t - said < 0.5) return;
  said = t;
  how->progress(written, total_bytes);
}

static const char *read_error(SRes res) {
  switch (res) {
    case SZ_ERROR_NO_ARCHIVE: return "This file isn’t a 7z archive";
    case SZ_ERROR_UNSUPPORTED: return "This 7z is packed in a way Ghost VR’s tool can’t unpack (a password, or a method it doesn’t know)";
    case SZ_ERROR_INPUT_EOF: return "This archive is cut short: download it again";
    case SZ_ERROR_READ: return "This archive couldn’t be read";
    case SZ_ERROR_MEM: return NULL;
    default: return "This archive is damaged: download it again";
  }
}

int gv_unpack7z(const char *from, const char *to, unsigned long long limit, const GvUnpack7zHow *with, GvUnpack7zDone *done,
                char *error, size_t error_size) {
  why = error;
  why_size = error_size;
  error[0] = 0;
  how = with;
  held = most = wanted = written = total_bytes = 0;
  said = now();
  memset(done, 0, sizeof *done);
  if (getenv("GV_UNPACK7Z_SMALL")) { pack_buffer = 7; side_buffer = 9; filter_buffer = 64; out_buffer = 13; }
  CrcGenerateTable();

  const int fd = open(from, O_RDONLY);
  if (fd < 0) return bad("%s: %s", from, strerror(errno));
  FileIn file = {{file_read, file_seek}, fd};
  CLookToRead2 look;
  LookToRead2_CreateVTable(&look, False);
  look.realStream = &file.vt;
  look.bufSize = 1 << 16;
  look.buf = TAKE(look.bufSize);
  LookToRead2_INIT(&look)
  CSzArEx db;
  SzArEx_Init(&db);
  Chain chain = {0};
  UInt16 *wide = NULL;
  size_t wide_cap = 0;
  Byte *block = NULL;
  int status = -1, out = -1;
  char path[PATH_MAX], name[PATH_MAX], part[PATH_MAX + 8];
  UInt32 current = (UInt32)-1, folder_crc = 0;

  SRes res = look.buf ? SzArEx_Open(&db, &look.vt, &counted, &counted) : SZ_ERROR_MEM;
  if (res != SZ_OK) {
    const char *text = read_error(res);
    if (text) bad("%s", text);
    else bad("This archive needs %llu MiB to read its list of files, and the console gave Ghost VR’s tool %llu MiB",
             (wanted + (1 << 20) - 1) >> 20, held >> 20);
    goto end;
  }
  // Every name and the whole size first: nothing is written for an archive that would be refused part way.
  for (UInt32 i = 0; i < db.NumFiles; i++) {
    const int named = name_of(&db, i, &wide, &wide_cap, name, sizeof name);
    if (named == -2) { bad("This archive’s names need more memory than the console gave Ghost VR’s tool"); goto end; }
    if (named < 0) { bad("This archive has a file that would land outside its folder"); goto end; }
    if (!SzArEx_IsDir(&db, i)) total_bytes += SzArEx_GetFileSize(&db, i);
  }
  if (total_bytes > limit) { bad("Archive exceeds the extraction size limit."); goto end; }
  snprintf(path, sizeof path, "%s", to);
  if (make_folders(path, 1)) goto end;
  if (!(block = TAKE(out_buffer))) { bad("This archive needs more memory than the console gave Ghost VR’s tool"); goto end; }

  for (UInt32 i = 0; i < db.NumFiles; i++) {
    name_of(&db, i, &wide, &wide_cap, name, sizeof name);
    if ((size_t)snprintf(path, sizeof path, "%s/%s", to, name) >= sizeof path) { bad("%s: the name is too long", name); goto end; }
    if (SzArEx_IsDir(&db, i)) { if (make_folders(path, 1)) goto end; continue; }
    if (make_folders(path, 0)) goto end;
    const UInt32 f = db.FileToFolder[i];
    UInt64 size = SzArEx_GetFileSize(&db, i);
    // A link is skipped (its bytes are only a name); Windows has none in what Ghost VR unpacks
    const int link = SzBitWithVals_Check(&db.Attribs, i) && (db.Attribs.Vals[i] & 0x8000)
                     && ((db.Attribs.Vals[i] >> 16) & S_IFMT) == S_IFLNK;
    if (f != current && f != (UInt32)-1) {
      if (chain.top && SzBitWithVals_Check(&db.db.FolderCRCs, current) && CRC_GET_DIGEST(folder_crc) != db.db.FolderCRCs.Vals[current]) {
        bad("This archive is damaged (block %u): download it again", current);
        goto end;
      }
      close_chain(&chain);
      if (open_folder(&chain, &db, f, fd)) goto end;
      current = f;
      folder_crc = CRC_INIT_VAL;
    }
    snprintf(part, sizeof part, "%s.part", path);
    if (!link && (out = how->create_part(part, 0666)) < 0) { bad("%s: %s", part, strerror(errno)); goto end; }
    UInt32 crc = CRC_INIT_VAL;
    while (size) {
      size_t got;
      res = pull(chain.top, block, size < out_buffer ? (size_t)size : out_buffer, &got);
      if (res != SZ_OK || !got) {
        if (res == SZ_ERROR_READ) bad("This archive couldn’t be read (%s)", name);
        else if (res == SZ_ERROR_INPUT_EOF) bad("This archive is cut short: download it again");
        else bad("This archive is damaged at %s: download it again", name);
        goto end;
      }
      crc = CrcUpdate(crc, block, got);
      folder_crc = CrcUpdate(folder_crc, block, got);
      if (!link && write_all(out, block, got)) { bad("%s: %s", part, strerror(errno)); goto end; }
      size -= got;
      written += got;
      tell(0);
    }
    if (link) continue;
    if (SzBitWithVals_Check(&db.CRCs, i) && CRC_GET_DIGEST(crc) != db.CRCs.Vals[i]) { bad("This archive is damaged at %s: download it again", name); goto end; }
    const int closed = close(out);
    out = -1;
    if (closed || chmod(part, 0666) || rename(part, path)) { bad("%s: %s", path, strerror(errno)); goto end; }
    done->files++;
  }
  if (chain.top && SzBitWithVals_Check(&db.db.FolderCRCs, current) && CRC_GET_DIGEST(folder_crc) != db.db.FolderCRCs.Vals[current]) {
    bad("This archive is damaged (block %u): download it again", current);
    goto end;
  }
  done->bytes = written;
  tell(1);
  status = 0;

end:
  if (out >= 0) { close(out); unlink(part); }
  close_chain(&chain);
  GIVE(block);
  GIVE(wide);
  SzArEx_Free(&db, &counted);
  GIVE(look.buf);
  close(fd);
  done->memory = most;
  return status;
}
