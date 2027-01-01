// i_pc98.c: FastDoom PC-98 video (PC-9821 PEGC / PC-386M 256 / 16 and 8 color dither)
// Part of the FastDoom PC-98 port. GPL v2 (same as FastDoom).

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <io.h>
#include <dos.h>
#include <conio.h>

#include "doomtype.h"
#include "doomdef.h"
#include "i_ibm.h"
#include "v_video.h"
#include "i_system.h"
#include "doomstat.h"
#include "m_menu.h"
#include "m_misc.h"
#include "i_gamma.h"
#include "fastmath.h"
#include "z_zone.h"
#include "r_main.h"
#include "w_wad.h"
#include "i_vga13h.h"
#include "i_pc98.h"

#if defined(MODE_13H) && defined(PC98)

#define PEGC_MODE ((byte volatile *)0xE0100)
#define PEGC_LFB ((byte volatile *)0xE0102)
#define PEGC_PITCH 640
#define BIOS_45C ((byte volatile *)0x45C)
#define BIOS_45C_PEGC 0x40

int g_pc98_video = PC98V_NONE;
void (*finishfunc)(void);
byte processedpalette[14 * 768];

static byte *s_vram;
static unsigned long s_vram_size;
static int s_active;
static byte s_mode31_al;
static byte s_mode31_bh;
static void (*s_copylines)(int y0, int y1, int x0, int x1);
static void (*s_copyview)(int y0, int y1, int x0, int x1);
static unsigned int s_copytics;
static unsigned int s_frames;
static unsigned int s_ctics[4];
static unsigned int s_ccnt[4];

static void PC98_Bios18(byte ah, byte al, byte bh, byte ch)
{
    union REGS r;

    memset(&r, 0, sizeof(r));
    r.h.ah = ah;
    r.h.al = al;
    r.h.bh = bh;
    r.h.ch = ch;
    int386(0x18, &r, &r);
}

static byte *PC98_MapPhys(unsigned long phys, unsigned long size)
{
    union REGS r;

    memset(&r, 0, sizeof(r));
    r.w.ax = 0x0800;
    r.w.bx = phys >> 16;
    r.w.cx = phys & 0xffff;
    r.w.si = size >> 16;
    r.w.di = size & 0xffff;
    int386(0x31, &r, &r);
    if (r.x.cflag)
        return NULL;
    return (byte *)(((unsigned long)r.w.bx << 16) | r.w.cx);
}

static void PC98_UnmapPhys(byte *lin)
{
    union REGS r;

    memset(&r, 0, sizeof(r));
    r.w.ax = 0x0801;
    r.w.bx = (unsigned long)lin >> 16;
    r.w.cx = (unsigned long)lin & 0xffff;
    int386(0x31, &r, &r);
}

static int PC98_IsNEC(void)
{
    return memcmp((void *)0xE8DD8, "Copyright (C) 1983 by NEC", 25) == 0;
}

static void PC98_Set16(void)
{
    outp(0x6a, 0x01);
    outp(0x6a, 0x07);
    outp(0x6a, 0x20);
    outp(0x6a, 0x06);
}

static void PC98_Set8(void)
{
    outp(0x6a, 0x00);
    outp(0x6a, 0x07);
    outp(0x6a, 0x20);
    outp(0x6a, 0x06);
}

static void PEGC_Set256(void)
{
    outp(0x6a, 0x00);
    outp(0x6a, 0x02);
    outp(0x6a, 0x07);
    outp(0x6a, 0x21);
    outp(0x6a, 0x06);
}

static int PEGC_Probe(void)
{
    byte save;
    byte m;
    byte t = 0;
    int ok = 0;

    outp(0xa2, 0x0c);
    PC98_Set16();
    save = *PEGC_MODE;
    *PEGC_MODE = 0xff;
    PEGC_Set256();
    m = *PEGC_MODE;
    if (m == 1) {
        ok = 1;
    } else if (m == 0) {
        *PEGC_MODE = 1;
        t = *PEGC_MODE;
        *PEGC_MODE = 0;
        ok = t != 0;
    }
    PC98_Set16();
    *PEGC_MODE = save;
    if (M_CheckParm("-copytime"))
        printf("PC-98: PEGC probe %02x %02x\n", m, t);
    return ok;
}

static int PEGC_Check(void)
{
    byte f = *BIOS_45C;
    int ok;

    if (!M_CheckParm("-copytime"))
        return (f & BIOS_45C_PEGC) || PEGC_Probe();
    printf("PC-98: BIOS 45C %02x\n", f);
    ok = PEGC_Probe();
    return (f & BIOS_45C_PEGC) || ok;
}

#define M386_R ((0xb0000 - 0xa8000) / 2)
#define M386_G ((0xb8000 - 0xa8000) / 2)
#define M386_I ((0xe0000 - 0xa8000) / 2)
#define PAIR_SIZE (65536 * 2 * (int)sizeof(unsigned long))
#define POTATO_SIZE (65536 * 3 * (int)sizeof(unsigned long))

typedef void (*m386row_t)(byte const *src, byte const *end, byte *dst, unsigned long const *tbl);

enum { ROW_HI, ROW_HI2, ROW_W, ROW_W2, ROW_P, ROW_P2, ROW_C16P, ROW_C8, ROW_C8W, ROW_C8P, ROW_PEGC, ROW_PEGCW, ROW_PEGCP, ROW_MAX };
#define ROW_BYTES 512
#define DOSMEM_END 0xa0000

static int s_ncol;
static byte *s_prev;
static byte s_valid[SCREENHEIGHT];
static byte s_map[256];
static byte s_paln[14 * 64 * 3];
static unsigned long *s_c2p;
static unsigned long *s_c2pw;
static unsigned long *s_c2pp;
static m386row_t s_rows[ROW_MAX];
static m386row_t s_row1;
static m386row_t s_roww1;
static void (*s_copyhi)(int y0, int y1, int x0, int x1);
static int s_c16_400;
static byte s_pa[256];
static byte s_pb[256];
static unsigned long s_c16p[2048];
static int s_rowhi = ROW_HI;
static int s_roww = ROW_W;
static int s_rowp = ROW_C16P;

static int PC98_Dist(byte const *a, byte const *b)
{
    int r = a[0] - b[0];
    int g = a[1] - b[1];
    int c = a[2] - b[2];

    return 3 * r * r + 4 * g * g + 2 * c * c;
}

static void PC98_Quantize(byte const *pal, int cnt)
{
    byte idx[256];
    int start[65];
    byte cen[64][3];
    long sum[64][4];
    int n = 1;
    int i;
    int j;
    int k;
    int it;

    for (i = 0; i < 256; i++)
        idx[i] = i;
    start[0] = 0;
    start[1] = 256;
    while (n < cnt)
    {
        int best = -1;
        int bestr = 0;
        int bestc = 0;

        for (j = 0; j < n; j++)
        {
            static int const w[3] = {3, 4, 2};
            for (k = 0; k < 3; k++)
            {
                int lo = 255;
                int hi = 0;
                for (i = start[j]; i < start[j + 1]; i++)
                {
                    int v = pal[idx[i] * 3 + k];
                    if (v < lo)
                        lo = v;
                    if (v > hi)
                        hi = v;
                }
                if ((hi - lo) * w[k] > bestr) {
                    bestr = (hi - lo) * w[k];
                    best = j;
                    bestc = k;
                }
            }
        }
        if (best < 0)
            break;
        for (i = start[best] + 1; i < start[best + 1]; i++)
        {
            byte v = idx[i];
            int m = i;
            while (m > start[best] && pal[idx[m - 1] * 3 + bestc] > pal[v * 3 + bestc])
            {
                idx[m] = idx[m - 1];
                m--;
            }
            idx[m] = v;
        }
        for (j = n; j > best; j--)
            start[j + 1] = start[j];
        start[best + 1] = (start[best] + start[best + 2]) / 2;
        n++;
    }
    for (j = 0; j < n; j++)
        for (i = start[j]; i < start[j + 1]; i++)
            s_map[idx[i]] = j;
    for (it = 0; it < 5; it++)
    {
        memset(sum, 0, sizeof(sum));
        for (i = 0; i < 256; i++)
        {
            for (k = 0; k < 3; k++)
                sum[s_map[i]][k] += pal[i * 3 + k];
            sum[s_map[i]][3]++;
        }
        for (j = 0; j < n; j++)
            if (sum[j][3])
                for (k = 0; k < 3; k++)
                    cen[j][k] = (sum[j][k] + sum[j][3] / 2) / sum[j][3];
        for (i = 0; i < 256; i++)
        {
            int bd = PC98_Dist(pal + i * 3, cen[s_map[i]]);
            for (j = 0; j < n; j++)
            {
                int d = PC98_Dist(pal + i * 3, cen[j]);
                if (d < bd) {
                    bd = d;
                    s_map[i] = j;
                }
            }
        }
    }
    j = s_map[0];
    for (i = 0; i < 256; i++)
    {
        if (s_map[i] == j)
            s_map[i] = 0;
        else if (s_map[i] == 0)
            s_map[i] = j;
    }
}

static unsigned long *M386_Expand(unsigned long t[][2], int shift)
{
    unsigned long *tbl;
    unsigned long *lo;
    unsigned long *hi;
    unsigned int w;

    tbl = Z_MallocUnowned(PAIR_SIZE, PU_STATIC);
    lo = tbl;
    hi = tbl + 65536;
    for (w = 0; w < 65536; w++)
    {
        lo[w] = t[w & 0xff][0] | (t[w >> 8][0] >> shift);
        hi[w] = t[w & 0xff][1] | (t[w >> 8][1] >> shift);
    }
    return tbl;
}

static unsigned long *M386_MakeTable(unsigned long dots, int shift)
{
    unsigned long t[256][2];
    unsigned int w;
    int k;

    for (w = 0; w < 256; w++)
    {
        byte c = s_map[w];
        t[w][0] = 0;
        t[w][1] = 0;
        for (k = 0; k < 4; k++)
        {
            if (c & (1 << k))
                t[w][0] |= dots << (k * 8);
            if (c & (0x10 << k))
                t[w][1] |= dots << (k * 8);
        }
    }
    return M386_Expand(t, shift);
}

#define C16_FREE 11

static byte const c16gray[16 - C16_FREE] = {109, 103, 97, 90, 80};

static int C16_Rep(int a)
{
    if (a == 0)
        return 0;
    if (a >= C16_FREE)
        return c16gray[a - C16_FREE];
    return -1;
}

static void C16_Pairs(byte const *pal)
{
    static int const wt[3] = {3, 4, 2};
    byte cen[16][3];
    long sum[16][4];
    int i;
    int a;
    int b;
    int k;
    int it;

    for (it = 0; it < 6; it++)
    {
        memset(sum, 0, sizeof(sum));
        for (i = 0; i < 256; i++)
        {
            for (k = 0; k < 3; k++)
                sum[s_map[i]][k] += pal[i * 3 + k];
            sum[s_map[i]][3]++;
        }
        for (a = 0; a < 16; a++)
        {
            int r = C16_Rep(a);
            for (k = 0; k < 3; k++)
            {
                if (r >= 0)
                    cen[a][k] = pal[r * 3 + k];
                else
                    cen[a][k] = sum[a][3] ? (sum[a][k] + sum[a][3] / 2) / sum[a][3] : 0;
            }
        }
        if (it == 5)
            break;
        for (i = 0; i < 256; i++)
        {
            int bd = PC98_Dist(pal + i * 3, cen[s_map[i]]);
            for (a = 0; a < 16; a++)
            {
                int d = PC98_Dist(pal + i * 3, cen[a]);
                if (d < bd) {
                    bd = d;
                    s_map[i] = a;
                }
            }
        }
    }
    for (i = 0; i < 256; i++)
    {
        long best = 0x7fffffffL;
        for (a = 0; a < 16; a++)
        {
            for (b = a; b < 16; b++)
            {
                long d = 0;
                for (k = 0; k < 3; k++)
                {
                    long e = 2 * pal[i * 3 + k] - cen[a][k] - cen[b][k];
                    long f = cen[a][k] - cen[b][k];
                    d += wt[k] * (4 * e * e + f * f);
                }
                if (d < best) {
                    best = d;
                    s_pa[i] = a;
                    s_pb[i] = b;
                }
            }
        }
    }
}

static unsigned long *C16_MakeTable(unsigned long da, unsigned long db, int shift)
{
    unsigned long t[256][2];
    unsigned int w;
    int k;

    for (w = 0; w < 256; w++)
    {
        t[w][0] = 0;
        t[w][1] = 0;
        for (k = 0; k < 4; k++)
        {
            if (s_pa[w] & (1 << k)) {
                t[w][0] |= da << (k * 8);
                t[w][1] |= db << (k * 8);
            }
            if (s_pb[w] & (1 << k)) {
                t[w][0] |= db << (k * 8);
                t[w][1] |= da << (k * 8);
            }
        }
    }
    return M386_Expand(t, shift);
}

static void C16_MakePotato(void)
{
    unsigned long p[4];
    unsigned long *e;
    unsigned int w;
    int o;
    int k;

    for (o = 0; o < 2; o++)
    {
        for (w = 0; w < 256; w++)
        {
            for (k = 0; k < 4; k++)
                p[k] = ((s_pa[w] & (1 << k)) ? (o ? 0x55 : 0xaa) : 0) | ((s_pb[w] & (1 << k)) ? (o ? 0xaa : 0x55) : 0);
            e = s_c16p + o * 1024 + w * 2;
            e[0] = p[0] | (p[1] << 16);
            e[1] = p[2] | (p[3] << 16);
            e[512] = (p[0] << 8) | (p[1] << 24);
            e[513] = (p[2] << 8) | (p[3] << 24);
        }
    }
}

static void C8_Patterns(unsigned long pat[][2])
{
    static byte const rank[2][2] = {{0, 2}, {3, 1}};
    static int const comp[3] = {2, 0, 1};
    int w;
    int o;
    int k;

    for (w = 0; w < 256; w++)
    {
        byte const *p = processedpalette + w * 3;
        int l = (3 * p[0] + 4 * p[1] + 2 * p[2]) / 9;

        pat[w][0] = 0;
        pat[w][1] = 0;
        for (k = 0; k < 3; k++)
        {
            int v = l + (p[comp[k]] - l) * 8 / 5;
            int n = v <= 0 ? 0 : (v * 4 + 127) / 255;
            for (o = 0; o < 2; o++)
            {
                if (rank[o][0] < n)
                    pat[w][o] |= 0x0aUL << (k * 8);
                if (rank[o][1] < n)
                    pat[w][o] |= 0x05UL << (k * 8);
            }
        }
    }
}

static void C8_FillTable(unsigned long *tbl, unsigned long pat[][2], int wide)
{
    unsigned long l[256];
    unsigned long r[256];
    unsigned int w;
    int o;

    for (o = 0; o < 2; o++, tbl += 65536)
    {
        for (w = 0; w < 256; w++)
        {
            unsigned long p = pat[w][o];
            l[w] = wide ? p << 4 : (p & 0x0c0c0c) << 4;
            r[w] = wide ? p : (p & 0x030303) << 4;
        }
        for (w = 0; w < 65536; w++)
            tbl[w] = l[w & 0xff] | r[w >> 8];
    }
}

static void C8_MakePotato(unsigned long pat[][2])
{
    unsigned long *e;
    int w;
    int o;

    for (o = 0; o < 2; o++)
    {
        for (w = 0; w < 256; w++)
        {
            unsigned long p = pat[w][o] * 0x11;
            e = s_c16p + o * 1024 + w * 2;
            e[0] = (p & 0xff) | ((p & 0xff00) << 8);
            e[1] = (p >> 16) & 0xff;
            e[512] = e[0] << 8;
            e[513] = e[1] << 8;
        }
    }
}

static void C8_Build(void)
{
    unsigned long pat[256][2];

    C8_Patterns(pat);
    C8_FillTable(s_c2p, pat, 0);
    if (s_c2pw)
        C8_FillTable(s_c2pw, pat, 1);
    C8_MakePotato(pat);
}

static unsigned long *C8_MakeWide(void)
{
    unsigned long pat[256][2];
    unsigned long *tbl = Z_MallocUnowned(PAIR_SIZE, PU_STATIC);

    C8_Patterns(pat);
    C8_FillTable(tbl, pat, 1);
    return tbl;
}

static unsigned long *M386_MakePotato(void)
{
    unsigned short m[256][6];
    unsigned long *tbl;
    unsigned int w;
    int k;

    for (w = 0; w < 256; w++)
        for (k = 0; k < 6; k++)
            m[w][k] = (s_map[w] & (1 << k)) ? 0xff : 0;
    tbl = Z_MallocUnowned(POTATO_SIZE, PU_STATIC);
    for (w = 0; w < 65536; w++)
    {
        unsigned short const *a = m[w & 0xff];
        unsigned short const *b = m[w >> 8];
        tbl[w * 2] = (a[0] | (b[0] << 8)) | ((unsigned long)(a[1] | (b[1] << 8)) << 16);
        tbl[w * 2 + 1] = (a[2] | (b[2] << 8)) | ((unsigned long)(a[3] | (b[3] << 8)) << 16);
        tbl[65536 * 2 + w] = (a[4] | (b[4] << 8)) | ((unsigned long)(a[5] | (b[5] << 8)) << 16);
    }
    return tbl;
}

static int PC98_ZoneFits(int size)
{
    memblock_t const *first = (memblock_t const *)((byte *)s_c2p - sizeof(memblock_t));
    memblock_t const *b = first;
    int run = 0;

    do {
        if (b->user && b->tag < PU_PURGELEVEL)
            run = 0;
        else
            run += b->size;
        if (run >= size + 64)
            return 1;
        b = b->next;
    } while (b != first);
    return 0;
}

void PC98_DetailTables(void)
{
    static int s_made = DETAIL_HIGH;

    if (!s_c2p || detailshift == s_made)
        return;
    s_made = detailshift;
    if (detailshift == DETAIL_HIGH)
        return;
    if (detailshift == DETAIL_POTATO) {
        if (g_pc98_video == PC98V_16 || g_pc98_video == PC98V_8 || s_c2pp)
            return;
        if (s_ncol && PC98_ZoneFits(POTATO_SIZE)) {
            s_c2pp = M386_MakePotato();
            return;
        }
    }
    if (!s_c2pw && PC98_ZoneFits(PAIR_SIZE)) {
        if (g_pc98_video == PC98V_8)
            s_c2pw = C8_MakeWide();
        else if (g_pc98_video == PC98V_16)
            s_c2pw = C16_MakeTable(0xa0, 0x50, 4);
        else
            s_c2pw = M386_MakeTable(0xf0, 4);
    }
}

static void M386_Row(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    next:
        mov cx, word ptr [esi+2]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+6]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+4]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2], cx
        mov cx, word ptr [esi+10]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+8]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+14]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+12]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2+2], cx
        mov cx, word ptr [esi+18]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+16]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+22]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+20]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+4], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2+4], cx
        mov cx, word ptr [esi+26]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+24]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+30]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+28]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+6], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2+6], cx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb next
        pop ebp
    }
}

static void M386_RowW(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextw:
        mov cl, [esi]
        mov ch, [esi+2]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+4]
        mov ch, [esi+6]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2], cx
        mov cl, [esi+8]
        mov ch, [esi+10]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+12]
        mov ch, [esi+14]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2+2], cx
        mov cl, [esi+16]
        mov ch, [esi+18]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+20]
        mov ch, [esi+22]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+4], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2+4], cx
        mov cl, [esi+24]
        mov ch, [esi+26]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+28]
        mov ch, [esi+30]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+6], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_I*2+6], cx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextw
        pop ebp
    }
}

static void M386_Row2(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    next2:
        mov cx, word ptr [esi+2]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+6]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+4]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2], cx
        mov cx, word ptr [esi+10]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+8]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+14]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+12]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+2], cx
        mov cx, word ptr [esi+18]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+16]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+22]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+20]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+4], cx
        mov cx, word ptr [esi+26]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+24]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+30]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+28]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+6], cx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb next2
        pop ebp
    }
}

static void M386_RowW2(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextw2:
        mov cl, [esi]
        mov ch, [esi+2]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+4]
        mov ch, [esi+6]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2], cx
        mov cl, [esi+8]
        mov ch, [esi+10]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+12]
        mov ch, [esi+14]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+2], cx
        mov cl, [esi+16]
        mov ch, [esi+18]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+20]
        mov ch, [esi+22]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+4], cx
        mov cl, [esi+24]
        mov ch, [esi+26]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+28]
        mov ch, [esi+30]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+6], cx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextw2
        pop ebp
    }
}

static void M386_RowP(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextp:
        mov cl, [esi]
        mov ch, [esi+4]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov [edi], ax
        shr eax, 16
        mov [edi+M386_R*2], ax
        mov [edi+M386_G*2], dx
        shr edx, 16
        mov [edi+M386_I*2], dx
        mov cl, [esi+8]
        mov ch, [esi+12]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov [edi+2], ax
        shr eax, 16
        mov [edi+M386_R*2+2], ax
        mov [edi+M386_G*2+2], dx
        shr edx, 16
        mov [edi+M386_I*2+2], dx
        mov cl, [esi+16]
        mov ch, [esi+20]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov [edi+4], ax
        shr eax, 16
        mov [edi+M386_R*2+4], ax
        mov [edi+M386_G*2+4], dx
        shr edx, 16
        mov [edi+M386_I*2+4], dx
        mov cl, [esi+24]
        mov ch, [esi+28]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov [edi+6], ax
        shr eax, 16
        mov [edi+M386_R*2+6], ax
        mov [edi+M386_G*2+6], dx
        shr edx, 16
        mov [edi+M386_I*2+6], dx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextp
        pop ebp
    }
}

static void M386_RowP2(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextp2:
        mov cl, [esi]
        mov ch, [esi+4]
        mov eax, [ebx+ecx*4]
        mov [edi], ax
        shr eax, 16
        mov [edi+M386_R*2], ax
        mov cl, [esi+8]
        mov ch, [esi+12]
        mov eax, [ebx+ecx*4]
        mov [edi+2], ax
        shr eax, 16
        mov [edi+M386_R*2+2], ax
        mov cl, [esi+16]
        mov ch, [esi+20]
        mov eax, [ebx+ecx*4]
        mov [edi+4], ax
        shr eax, 16
        mov [edi+M386_R*2+4], ax
        mov cl, [esi+24]
        mov ch, [esi+28]
        mov eax, [ebx+ecx*4]
        mov [edi+6], ax
        shr eax, 16
        mov [edi+M386_R*2+6], ax
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextp2
        pop ebp
    }
}

static void C16_RowP(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextc:
        mov cl, [esi]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+4]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi], ax
        shr eax, 16
        mov [edi+M386_R*2], ax
        mov [edi+M386_G*2], dx
        shr edx, 16
        mov [edi+M386_I*2], dx
        mov cl, [esi+8]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+12]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi+2], ax
        shr eax, 16
        mov [edi+M386_R*2+2], ax
        mov [edi+M386_G*2+2], dx
        shr edx, 16
        mov [edi+M386_I*2+2], dx
        mov cl, [esi+16]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+20]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi+4], ax
        shr eax, 16
        mov [edi+M386_R*2+4], ax
        mov [edi+M386_G*2+4], dx
        shr edx, 16
        mov [edi+M386_I*2+4], dx
        mov cl, [esi+24]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+28]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi+6], ax
        shr eax, 16
        mov [edi+M386_R*2+6], ax
        mov [edi+M386_G*2+6], dx
        shr edx, 16
        mov [edi+M386_I*2+6], dx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextc
        pop ebp
    }
}

static void C8_Row(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    next8:
        mov cx, word ptr [esi+2]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+6]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+4]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2], cx
        mov cx, word ptr [esi+10]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+8]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+14]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+12]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+2], cx
        mov cx, word ptr [esi+18]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+16]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+22]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+20]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+4], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+4], cx
        mov cx, word ptr [esi+26]
        mov eax, [ebx+ecx*4]
        shr eax, 4
        mov cx, word ptr [esi+24]
        or eax, [ebx+ecx*4]
        mov cx, word ptr [esi+30]
        mov edx, [ebx+ecx*4]
        shr edx, 4
        mov cx, word ptr [esi+28]
        or edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+6], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+6], cx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb next8
        pop ebp
    }
}

static void C8_RowW(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextw8:
        mov cl, [esi]
        mov ch, [esi+2]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+4]
        mov ch, [esi+6]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2], cx
        mov cl, [esi+8]
        mov ch, [esi+10]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+12]
        mov ch, [esi+14]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+2], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+2], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+2], cx
        mov cl, [esi+16]
        mov ch, [esi+18]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+20]
        mov ch, [esi+22]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+4], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+4], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+4], cx
        mov cl, [esi+24]
        mov ch, [esi+26]
        mov eax, [ebx+ecx*4]
        mov cl, [esi+28]
        mov ch, [esi+30]
        mov edx, [ebx+ecx*4]
        mov cl, al
        mov ch, dl
        mov [edi+6], cx
        mov cl, ah
        mov ch, dh
        mov [edi+M386_R*2+6], cx
        shr eax, 16
        shr edx, 16
        mov cl, al
        mov ch, dl
        mov [edi+M386_G*2+6], cx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextw8
        pop ebp
    }
}

static void C8_RowP(byte const *src, byte const *end, byte *dst, unsigned long const *tbl)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, tbl
        push ebp
        mov ebp, eax
        xor ecx, ecx
    nextc8:
        mov cl, [esi]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+4]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi], ax
        shr eax, 16
        mov [edi+M386_R*2], ax
        mov [edi+M386_G*2], dx
        mov cl, [esi+8]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+12]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi+2], ax
        shr eax, 16
        mov [edi+M386_R*2+2], ax
        mov [edi+M386_G*2+2], dx
        mov cl, [esi+16]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+20]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi+4], ax
        shr eax, 16
        mov [edi+M386_R*2+4], ax
        mov [edi+M386_G*2+4], dx
        mov cl, [esi+24]
        mov eax, [ebx+ecx*8]
        mov edx, [ebx+ecx*8+4]
        mov cl, [esi+28]
        or eax, [ebx+ecx*8+2048]
        or edx, [ebx+ecx*8+2052]
        mov [edi+6], ax
        shr eax, 16
        mov [edi+M386_R*2+6], ax
        mov [edi+M386_G*2+6], dx
        add esi, 32
        add edi, 8
        cmp esi, ebp
        jb nextc8
        pop ebp
    }
}

static void PEGC_Row(byte const *src, byte const *end, byte *dst, unsigned long const *prev)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, prev
        push ebp
        mov ebp, eax
        sub ebx, esi
    nextph:
        mov eax, [esi]
        cmp eax, [esi+ebx]
        je ph0
        mov [esi+ebx], eax
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi], ecx
        mov [edi+640], ecx
        shr eax, 16
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+4], ecx
        mov [edi+644], ecx
    ph0:
        mov eax, [esi+4]
        cmp eax, [esi+ebx+4]
        je ph1
        mov [esi+ebx+4], eax
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+8], ecx
        mov [edi+648], ecx
        shr eax, 16
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+12], ecx
        mov [edi+652], ecx
    ph1:
        mov eax, [esi+8]
        cmp eax, [esi+ebx+8]
        je ph2
        mov [esi+ebx+8], eax
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+16], ecx
        mov [edi+656], ecx
        shr eax, 16
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+20], ecx
        mov [edi+660], ecx
    ph2:
        mov eax, [esi+12]
        cmp eax, [esi+ebx+12]
        je ph3
        mov [esi+ebx+12], eax
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+24], ecx
        mov [edi+664], ecx
        shr eax, 16
        mov cl, ah
        mov ch, ah
        shl ecx, 16
        mov cl, al
        mov ch, al
        mov [edi+28], ecx
        mov [edi+668], ecx
    ph3:
        add esi, 16
        add edi, 32
        cmp esi, ebp
        jb nextph
        pop ebp
    }
}

static void PEGC_RowW(byte const *src, byte const *end, byte *dst, unsigned long const *prev)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, prev
        push ebp
        mov ebp, eax
        sub ebx, esi
    nextpw:
        mov eax, [esi]
        cmp eax, [esi+ebx]
        je pw0
        mov [esi+ebx], eax
        mov ecx, eax
        shl ecx, 16
        mov cx, ax
        mov [edi], ecx
        mov [edi+640], ecx
        mov ecx, eax
        shr ecx, 16
        mov ax, cx
        mov [edi+4], eax
        mov [edi+644], eax
    pw0:
        mov eax, [esi+4]
        cmp eax, [esi+ebx+4]
        je pw1
        mov [esi+ebx+4], eax
        mov ecx, eax
        shl ecx, 16
        mov cx, ax
        mov [edi+8], ecx
        mov [edi+648], ecx
        mov ecx, eax
        shr ecx, 16
        mov ax, cx
        mov [edi+12], eax
        mov [edi+652], eax
    pw1:
        mov eax, [esi+8]
        cmp eax, [esi+ebx+8]
        je pw2
        mov [esi+ebx+8], eax
        mov ecx, eax
        shl ecx, 16
        mov cx, ax
        mov [edi+16], ecx
        mov [edi+656], ecx
        mov ecx, eax
        shr ecx, 16
        mov ax, cx
        mov [edi+20], eax
        mov [edi+660], eax
    pw2:
        mov eax, [esi+12]
        cmp eax, [esi+ebx+12]
        je pw3
        mov [esi+ebx+12], eax
        mov ecx, eax
        shl ecx, 16
        mov cx, ax
        mov [edi+24], ecx
        mov [edi+664], ecx
        mov ecx, eax
        shr ecx, 16
        mov ax, cx
        mov [edi+28], eax
        mov [edi+668], eax
    pw3:
        add esi, 16
        add edi, 32
        cmp esi, ebp
        jb nextpw
        pop ebp
    }
}

static void PEGC_RowP(byte const *src, byte const *end, byte *dst, unsigned long const *prev)
{
    _asm {
        mov esi, src
        mov eax, end
        mov edi, dst
        mov ebx, prev
        push ebp
        mov ebp, eax
        sub ebx, esi
    nextpp:
        mov eax, [esi]
        cmp eax, [esi+ebx]
        je pp0
        mov [esi+ebx], eax
        mov [edi], eax
        mov [edi+640], eax
        mov [edi+4], eax
        mov [edi+644], eax
    pp0:
        mov eax, [esi+4]
        cmp eax, [esi+ebx+4]
        je pp1
        mov [esi+ebx+4], eax
        mov [edi+8], eax
        mov [edi+648], eax
        mov [edi+12], eax
        mov [edi+652], eax
    pp1:
        mov eax, [esi+8]
        cmp eax, [esi+ebx+8]
        je pp2
        mov [esi+ebx+8], eax
        mov [edi+16], eax
        mov [edi+656], eax
        mov [edi+20], eax
        mov [edi+660], eax
    pp2:
        mov eax, [esi+12]
        cmp eax, [esi+ebx+12]
        je pp3
        mov [esi+ebx+12], eax
        mov [edi+24], eax
        mov [edi+664], eax
        mov [edi+28], eax
        mov [edi+668], eax
    pp3:
        add esi, 16
        add edi, 32
        cmp esi, ebp
        jb nextpp
        pop ebp
    }
}

static byte *PC98_DosAlloc(unsigned int size)
{
    union REGS r;

    memset(&r, 0, sizeof(r));
    r.w.ax = 0x0100;
    r.w.bx = (size + 15) >> 4;
    int386(0x31, &r, &r);
    if (r.x.cflag)
        return NULL;
    return (byte *)((unsigned long)r.w.ax << 4);
}

static void PC98_InitRows(void)
{
    byte *p;
    int i;

    s_rows[ROW_HI] = M386_Row;
    s_rows[ROW_HI2] = M386_Row2;
    s_rows[ROW_W] = M386_RowW;
    s_rows[ROW_W2] = M386_RowW2;
    s_rows[ROW_P] = M386_RowP;
    s_rows[ROW_P2] = M386_RowP2;
    s_rows[ROW_C16P] = C16_RowP;
    s_rows[ROW_C8] = C8_Row;
    s_rows[ROW_C8W] = C8_RowW;
    s_rows[ROW_C8P] = C8_RowP;
    s_rows[ROW_PEGC] = PEGC_Row;
    s_rows[ROW_PEGCW] = PEGC_RowW;
    s_rows[ROW_PEGCP] = PEGC_RowP;
    if ((unsigned int)s_rows[0] < DOSMEM_END)
        return;
    p = PC98_DosAlloc(ROW_BYTES * ROW_MAX);
    if (!p)
        return;
    for (i = 0; i < ROW_MAX; i++, p += ROW_BYTES)
    {
        memcpy(p, (void const *)s_rows[i], ROW_BYTES);
        s_rows[i] = (m386row_t)p;
    }
}

static void M386_Copy(m386row_t row0, unsigned long const *t0, m386row_t row1, unsigned long const *t1, int y0, int y1, int x0, int x1)
{
    int n = x1 - x0;
    int y;

    for (y = y0; y < y1; y++)
    {
        byte const *src = backbuffer + y * SCREENWIDTH + x0;
        byte *dst = (byte *)(0xa8000 + y * 80 + x0 / 4);

        outp(0xa6, 0);
        row0(src, src + n, dst, t0);
        outp(0xa6, 1);
        row1(src, src + n, dst, t1);
    }
}

static void M386_CopyHi(int y0, int y1, int x0, int x1)
{
    M386_Copy(s_rows[ROW_HI], s_c2p, s_row1, s_c2p + 65536, y0, y1, x0, x1);
}

static void C16_Copy(m386row_t row, unsigned long const *tbl, int odd, int y0, int y1, int x0, int x1)
{
    int n = x1 - x0;
    int y;

    for (y = y0; y < y1; y++)
    {
        byte const *src = backbuffer + y * SCREENWIDTH + x0;

        if (s_c16_400) {
            byte *dst = (byte *)(0xa8000 + y * 160 + x0 / 4);
            row(src, src + n, dst, tbl);
            row(src, src + n, dst + 80, tbl + odd);
        } else {
            byte *dst = (byte *)(0xa8000 + y * 80 + x0 / 4);
            row(src, src + n, dst, (y & 1) ? tbl + odd : tbl);
        }
    }
}

static void C16_CopyHi(int y0, int y1, int x0, int x1)
{
    C16_Copy(s_rows[s_rowhi], s_c2p, 65536, y0, y1, x0, x1);
}

static void C16_CopyView(int y0, int y1, int x0, int x1)
{
    PC98_DetailTables();
    if (detailshift == DETAIL_HIGH || menuactive || automapactive || paused)
        C16_Copy(s_rows[s_rowhi], s_c2p, 65536, y0, y1, x0, x1);
    else if (detailshift == DETAIL_POTATO)
        C16_Copy(s_rows[s_rowp], s_c16p, 1024, y0, y1, x0, x1);
    else if (s_c2pw)
        C16_Copy(s_rows[s_roww], s_c2pw, 65536, y0, y1, x0, x1);
    else
        C16_Copy(s_rows[s_rowhi], s_c2p, 65536, y0, y1, x0, x1);
    if (y0 < y1)
        memset(s_valid + y0, 0, y1 - y0);
}

static int PC98_Same32(unsigned long const *a, unsigned long const *b)
{
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]
        && a[4] == b[4] && a[5] == b[5] && a[6] == b[6] && a[7] == b[7];
}

static void PC98_CopyLines(int y0, int y1, int x0, int x1)
{
    int y;

    for (y = y0; y < y1; y++)
    {
        byte const *src = backbuffer + y * SCREENWIDTH;
        byte *prev = s_prev + y * SCREENWIDTH;
        int a = x0;
        int b = x1;

        if (s_valid[y]) {
            while (a < b && PC98_Same32((unsigned long const *)(src + a), (unsigned long const *)(prev + a)))
                a += 32;
            while (b > a && PC98_Same32((unsigned long const *)(src + b - 32), (unsigned long const *)(prev + b - 32)))
                b -= 32;
            if (a == b)
                continue;
        }
        s_copyhi(y, y + 1, a, b);
        memcpy(prev + a, src + a, b - a);
        if (x0 == 0 && x1 == SCREENWIDTH)
            s_valid[y] = 1;
    }
}

static void M386_CopyView(int y0, int y1, int x0, int x1)
{
    PC98_DetailTables();
    if (detailshift == DETAIL_HIGH || menuactive || automapactive || paused)
        M386_Copy(s_rows[ROW_HI], s_c2p, s_row1, s_c2p + 65536, y0, y1, x0, x1);
    else if (detailshift == DETAIL_POTATO && s_c2pp)
        M386_Copy(s_rows[ROW_P], s_c2pp, s_rows[ROW_P2], s_c2pp + 65536 * 2, y0, y1, x0, x1);
    else if (s_c2pw)
        M386_Copy(s_rows[ROW_W], s_c2pw, s_roww1, s_c2pw + 65536, y0, y1, x0, x1);
    else
        M386_Copy(s_rows[ROW_HI], s_c2p, s_row1, s_c2p + 65536, y0, y1, x0, x1);
    if (y0 < y1)
        memset(s_valid + y0, 0, y1 - y0);
}

static void M386_Clear(void)
{
    static unsigned long const plane[4] = {0xa8000, 0xb0000, 0xb8000, 0xe0000};
    int k;

    outp(0xa6, 1);
    for (k = 0; k < 4; k++)
        SetDWords((byte *)plane[k], 0, 32768 / 4);
    outp(0xa6, 0);
    for (k = 0; k < 4; k++)
        SetDWords((byte *)plane[k], 0, 32768 / 4);
}

static int M386_Init(void)
{
    int i;

    for (i = 0; i < 256; i++)
        s_map[i] = i;
    PC98_InitRows();
    s_row1 = s_rows[ROW_HI];
    s_roww1 = s_rows[ROW_W];
    if (s_ncol)
        PC98_Quantize(W_CacheLumpName("PLAYPAL", PU_CACHE), s_ncol);
    s_c2p = M386_MakeTable(0xc0, 2);
    if (s_ncol) {
        s_row1 = s_rows[ROW_HI2];
        s_roww1 = s_rows[ROW_W2];
    }
    s_prev = Z_MallocUnowned(SCREENWIDTH * SCREENHEIGHT, PU_STATIC);
    memset(s_valid, 0, sizeof(s_valid));
    outp(0xa2, 0x0c);
    PC98_Set16();
    PC98_Bios18(0x42, 0, 0, 0x80);
    outp(0x68, 0x08);
    outp(0xa4, 0);
    outp(0xa6, 0);
    M386_Clear();
    outp(0xc06, 0xd8);
    outp(0xc07, 0xd8);
    outp(0x6a, 0x02);
    PC98_Bios18(0x0d, 0, 0, 0);
    outp(0xa2, 0x0d);
    s_copyhi = M386_CopyHi;
    s_copylines = PC98_CopyLines;
    s_copyview = M386_CopyView;
    return 1;
}

static void M386_Shutdown(void)
{
    outp(0xa2, 0x0c);
    M386_Clear();
    PC98_Bios18(0x42, 0, 0, 0xc0);
    PC98_Set16();
    outp(0xa6, 0);
    PC98_Bios18(0x0c, 0, 0, 0);
}

static int C16_Init(void)
{
    byte const *pal = W_CacheLumpName("PLAYPAL", PU_CACHE);

    PC98_InitRows();
    PC98_Quantize(pal, C16_FREE);
    C16_Pairs(pal);
    s_c2p = C16_MakeTable(0x80, 0x40, 2);
    C16_MakePotato();
    s_prev = Z_MallocUnowned(SCREENWIDTH * SCREENHEIGHT, PU_STATIC);
    memset(s_valid, 0, sizeof(s_valid));
    outp(0xa2, 0x0c);
    PC98_Set16();
    PC98_Bios18(0x42, 0, 0, s_c16_400 ? 0xc0 : 0x80);
    outp(0x68, 0x08);
    outp(0xa4, 0);
    outp(0xa6, 0);
    M386_Clear();
    PC98_Bios18(0x0d, 0, 0, 0);
    outp(0xa2, 0x0d);
    s_copyhi = C16_CopyHi;
    s_copylines = PC98_CopyLines;
    s_copyview = C16_CopyView;
    return 1;
}

static void C8_Palette(int on)
{
    static byte const pair[4][2] = {{3, 7}, {1, 5}, {2, 6}, {0, 4}};
    int i;

    for (i = 0; i < 4; i++)
        outp(0xa8 + i * 2, ((pair[i][0] | on) << 4) | pair[i][1] | on);
}

static int C8_Init(void)
{
    PC98_InitRows();
    s_rowhi = ROW_C8;
    s_roww = ROW_C8W;
    s_rowp = ROW_C8P;
    s_c2p = Z_MallocUnowned(PAIR_SIZE, PU_STATIC);
    memset(s_c2p, 0, PAIR_SIZE);
    s_prev = Z_MallocUnowned(SCREENWIDTH * SCREENHEIGHT, PU_STATIC);
    memset(s_valid, 0, sizeof(s_valid));
    outp(0xa2, 0x0c);
    PC98_Set16();
    PC98_Bios18(0x42, 0, 0, s_c16_400 ? 0xc0 : 0x80);
    outp(0x68, 0x08);
    outp(0xa4, 0);
    outp(0xa6, 0);
    M386_Clear();
    PC98_Set8();
    C8_Palette(0);
    PC98_Bios18(0x0d, 0, 0, 0);
    outp(0xa2, 0x0d);
    s_copyhi = C16_CopyHi;
    s_copylines = PC98_CopyLines;
    s_copyview = C16_CopyView;
    return 1;
}

static void C8_Shutdown(void)
{
    outp(0xa2, 0x0c);
    C8_Palette(0);
    M386_Clear();
    PC98_Bios18(0x42, 0, 0, 0xc0);
    PC98_Bios18(0x0c, 0, 0, 0);
}

static void C16_Shutdown(void)
{
    outp(0xa2, 0x0c);
    M386_Clear();
    PC98_Bios18(0x42, 0, 0, 0xc0);
    PC98_Bios18(0x0c, 0, 0, 0);
}

static void PEGC_Copy(m386row_t row, int y0, int y1, int x0, int x1)
{
    int y;

    for (y = y0; y < y1; y++)
    {
        byte const *src = backbuffer + y * SCREENWIDTH;

        row(src + x0, src + x1, s_vram + y * (PEGC_PITCH * 2) + x0 * 2, (unsigned long const *)(s_prev + y * SCREENWIDTH + x0));
    }
}

static void PEGC_CopyLines(int y0, int y1, int x0, int x1)
{
    int y;

    for (y = y0; y < y1; y++)
    {
        if (!s_valid[y]) {
            byte const *src = backbuffer + y * SCREENWIDTH;
            byte *prev = s_prev + y * SCREENWIDTH;
            int x;

            for (x = 0; x < SCREENWIDTH; x++)
                prev[x] = ~src[x];
            s_valid[y] = 1;
        }
    }
    PEGC_Copy(s_rows[ROW_PEGC], y0, y1, x0, x1);
}

static void PEGC_CopyView(int y0, int y1, int x0, int x1)
{
    if (detailshift == DETAIL_HIGH || menuactive || automapactive || paused) {
        PEGC_CopyLines(y0, y1, x0, x1);
        return;
    }
    PEGC_Copy(s_rows[detailshift == DETAIL_POTATO ? ROW_PEGCP : ROW_PEGCW], y0, y1, x0, x1);
    if (y0 < y1)
        memset(s_valid + y0, 0, y1 - y0);
}

static int PEGC_Init(void)
{
    union REGS r;
    unsigned long phys;

    memset(&r, 0, sizeof(r));
    r.h.ah = 0x31;
    int386(0x18, &r, &r);
    s_mode31_al = r.h.al;
    s_mode31_bh = r.h.bh;

    phys = (inp(0x43b) & 0x04) ? 0xfff00000UL : 0x00f00000UL;
    if (M_CheckParm("-pegcf00"))
        phys = 0x00f00000UL;
    if (M_CheckParm("-pegcfff"))
        phys = 0xfff00000UL;
    s_vram_size = 0x80000UL;
    s_vram = PC98_MapPhys(phys, s_vram_size);
    if (!s_vram) {
        printf("PC-98: PEGC VRAM %08lX not mapped (DPMI)\n", phys);
        return 0;
    }
    PC98_InitRows();
    s_prev = Z_MallocUnowned(SCREENWIDTH * SCREENHEIGHT, PU_STATIC);
    memset(s_valid, 0, sizeof(s_valid));

    outp(0xa2, 0x0c);
    PC98_Bios18(0x42, 0, 0, 0xc0);
    PC98_Bios18(0x4d, 0, 0, 1);
    PC98_Bios18(0x30, ((s_mode31_al & 0x0c) == 0x0c) ? 0x0c : 0x08, 0x21, 0);
    PEGC_Set256();
    *PEGC_MODE = 0;
    outp(0x6a, 0x63);
    *PEGC_LFB = 1;
    SetDWords(s_vram, 0, PEGC_PITCH * 400 / 4);
    PC98_Bios18(0x0d, 0, 0, 0);
    outp(0xa2, 0x0d);
    s_copylines = PEGC_CopyLines;
    s_copyview = PEGC_CopyView;
    return 1;
}

static void PEGC_Shutdown(void)
{
    outp(0xa2, 0x0c);
    *PEGC_LFB = 0;
    PC98_Bios18(0x42, 0, 0, 0xc0);
    PC98_Bios18(0x4d, 0, 0, 0);
    PC98_Bios18(0x30, ((s_mode31_al & 0x0c) == 0x0c) ? 0x0c : 0x08, s_mode31_bh & 0x33, 0);
    PC98_Set16();
    PC98_Bios18(0x0c, 0, 0, 0);
    if (s_vram)
        PC98_UnmapPhys(s_vram);
    s_vram = NULL;
}

#define PC98_MSGLINES 16

static void PC98_Copy(int k, void (*f)(int, int, int, int), int y0, int y1, int x0, int x1)
{
    unsigned int t0 = ticcount;

    f(y0, y1, x0, x1);
    s_ctics[k] += ticcount - t0;
    s_ccnt[k]++;
}

static void PC98_FinishUpdate(void)
{
    unsigned int t0 = ticcount;

    if (updatestate & I_FULLSCRN)
    {
        PC98_Copy(0, s_copylines, 0, SCREENHEIGHT, 0, SCREENWIDTH);
        updatestate = I_NOUPDATE;
    }
    if (updatestate & I_FULLVIEW)
    {
        if ((updatestate & I_MESSAGES) && screenblocks > 7)
        {
            int y = startscreen / SCREENWIDTH;
            if (y < PC98_MSGLINES)
                y = PC98_MSGLINES;
            PC98_Copy(2, s_copylines, 0, PC98_MSGLINES, 0, SCREENWIDTH);
            PC98_Copy(1, s_copyview, y, endscreen / SCREENWIDTH, viewwindowx, viewwindowx + scaledviewwidth);
            updatestate &= ~(I_FULLVIEW | I_MESSAGES);
        }
        else
        {
            PC98_Copy(1, s_copyview, startscreen / SCREENWIDTH, endscreen / SCREENWIDTH, viewwindowx, viewwindowx + scaledviewwidth);
            updatestate &= ~I_FULLVIEW;
        }
    }
    if (updatestate & I_STATBAR)
    {
        PC98_Copy(3, s_copylines, SCREENHEIGHT - SBARHEIGHT, SCREENHEIGHT, 0, SCREENWIDTH);
        updatestate &= ~I_STATBAR;
    }
    if (updatestate & I_MESSAGES)
    {
        PC98_Copy(2, s_copylines, 0, PC98_MSGLINES, 0, SCREENWIDTH);
        updatestate &= ~I_MESSAGES;
    }
    s_copytics += ticcount - t0;
    s_frames++;
}

void I_UpdateFinishFunc(void)
{
    finishfunc = PC98_FinishUpdate;
}

void I_CleanupVRAMbuffer(void)
{
}

void I_ProcessPalette(byte *palette)
{
    byte const *g = gammatable;
    int i;

    for (i = 0; i < 14 * 768; i++)
    {
        byte v = g[palette[i]];
        processedpalette[i] = (v << 2) | (v >> 4);
    }
    if (g_pc98_video == PC98V_8) {
        C8_Build();
        memset(s_valid, 0, sizeof(s_valid));
        updatestate |= I_FULLSCRN;
        return;
    }
    if (s_ncol)
    {
        int p;
        for (p = 0; p < 14; p++)
        {
            unsigned int sum[64][4];
            byte const *s = processedpalette + p * 768;
            byte *d = s_paln + p * s_ncol * 3;
            int k;

            memset(sum, 0, sizeof(sum));
            for (i = 0; i < 256; i++)
            {
                for (k = 0; k < 3; k++)
                    sum[s_map[i]][k] += s[i * 3 + k];
                sum[s_map[i]][3]++;
            }
            for (i = 0; i < s_ncol; i++)
            {
                int r = (g_pc98_video == PC98V_16) ? C16_Rep(i) : -1;
                for (k = 0; k < 3; k++)
                {
                    if (r >= 0)
                        d[i * 3 + k] = s[r * 3 + k];
                    else
                        d[i * 3 + k] = sum[i][3] ? (sum[i][k] + sum[i][3] / 2) / sum[i][3] : 0;
                }
            }
        }
        for (i = 0; i < 14 * s_ncol * 3; i++)
        {
            if (g_pc98_video == PC98V_16)
                s_paln[i] = (s_paln[i] * 15 + 127) / 255;
            else
                s_paln[i] = (s_paln[i] << 4) | (s_paln[i] >> 4);
        }
    }
    else if (g_pc98_video == PC98V_386M)
    {
        for (i = 0; i < 14 * 768; i++)
            processedpalette[i] = (processedpalette[i] << 4) | (processedpalette[i] >> 4);
    }
}

void I_SetPalette(int numpalette)
{
    byte const *p = processedpalette + Mul768(numpalette);
    int n = 256;
    int i;

    if (g_pc98_video == PC98V_8) {
        C8_Palette((numpalette >= 3 && numpalette <= 8) ? 2 : 0);
        return;
    }
    if (s_ncol)
    {
        p = s_paln + numpalette * s_ncol * 3;
        n = s_ncol;
    }
    for (i = 0; i < n; i++, p += 3)
    {
        outp(0xa8, i);
        outp(0xaa, p[1]);
        outp(0xac, p[0]);
        outp(0xae, p[2]);
    }
}

void PC98_CheckFiles(void)
{
    if (access("TEXT\\PROG.TXT", R_OK) == 0)
        return;
    printf("FDOOM98: TEXT\\PROG.TXT not found in the current folder.\n");
    printf("Copy the whole FDOOM98 folder, CD to it and run FDOOM98.\n");
    exit(1);
}

void PC98_Detect(void)
{
    if (M_CheckParm("-8"))
        g_pc98_video = PC98V_8;
    else if (M_CheckParm("-16"))
        g_pc98_video = PC98V_16;
    else if (M_CheckParm("-386m"))
        g_pc98_video = PC98V_386M;
    else if (M_CheckParm("-pegc"))
        g_pc98_video = PC98V_PEGC;
    else if (!PC98_IsNEC())
        g_pc98_video = PC98V_386M;
    else if (PEGC_Check())
        g_pc98_video = PC98V_PEGC;
    else
        g_pc98_video = PC98V_16;

    switch (g_pc98_video) {
    case PC98V_PEGC:
        printf("PC-98: PC-9821 PEGC 256 colors\n");
        break;
    case PC98V_386M:
        s_ncol = M_CheckParm("-256") ? 0 : 64;
        printf("PC-98: EPSON PC-386M %d colors (640x200)\n", s_ncol ? 64 : 256);
        break;
    case PC98V_8:
        s_c16_400 = M_CheckParm("-400") != 0;
        printf("PC-98: 8 digital colors dither (640x%d)\n", s_c16_400 ? 400 : 200);
        break;
    default:
        s_ncol = 16;
        s_c16_400 = M_CheckParm("-400") != 0;
        printf("PC-98: 16 colors dither (640x%d)\n", s_c16_400 ? 400 : 200);
        break;
    }
}

void PC98_InitGraphics(void)
{
    int ok = 0;

    finishfunc = PC98_FinishUpdate;
    if (g_pc98_video == PC98V_PEGC)
        ok = PEGC_Init();
    else if (g_pc98_video == PC98V_386M)
        ok = M386_Init();
    else if (g_pc98_video == PC98V_16)
        ok = C16_Init();
    else if (g_pc98_video == PC98V_8)
        ok = C8_Init();
    if (!ok)
        I_Error(0);
    s_active = 1;
    pcscreen = destscreen = s_vram;
}

#define STACK_SIZE 16384
#define STACK_FILL 0xee

static byte s_stack[STACK_SIZE];

extern void PC98_CallOnStack(void (*func)(void), byte *stack);
#pragma aux PC98_CallOnStack = \
    "mov esi, esp" \
    "mov esp, edx" \
    "call eax" \
    "mov esp, esi" \
    parm [eax] [edx] modify [eax ebx ecx edx esi edi];

void PC98_RunOnHotStack(void (*func)(void))
{
    memset(s_stack, STACK_FILL, STACK_SIZE);
    PC98_CallOnStack(func, s_stack + STACK_SIZE);
}

static unsigned int PC98_StackUsed(void)
{
    unsigned int n = 0;

    while (n < STACK_SIZE && s_stack[n] == STACK_FILL)
        n++;
    return STACK_SIZE - n;
}

#define SPEED_SIZE 32000
#define SPEED_TICS 35

static void PC98_ReadDWords(void const *src, int n)
{
    _asm {
        push esi
        mov esi, src
        mov ecx, n
        cld
        rep lodsd
        pop esi
    }
}

static unsigned int PC98_Speed(byte *mem, int wr)
{
    unsigned int n = 0;
    unsigned int t = ticcount;

    while (ticcount == t && n < 100000)
        n++;
    n = 0;
    t = ticcount;
    while (ticcount - t < SPEED_TICS && n < 100000) {
        if (wr)
            SetDWords(mem, 0, SPEED_SIZE / 4);
        else
            PC98_ReadDWords(mem, SPEED_SIZE / 4);
        n++;
    }
    return n * (SPEED_SIZE / 1000) * 35 / SPEED_TICS;
}

void PC98_ShutdownGraphics(void)
{
    unsigned int sp[5];
    byte *low;
    byte *high;

    if (!s_active)
        return;
    if (M_CheckParm("-copytime")) {
        sp[0] = PC98_Speed(g_pc98_video == PC98V_PEGC ? s_vram : (byte *)0xa8000, 1);
        high = s_prev ? s_prev : backbuffer;
        sp[1] = PC98_Speed(high, 1);
        sp[2] = PC98_Speed(high, 0);
        low = (unsigned int)backbuffer < DOSMEM_END ? backbuffer : PC98_DosAlloc(SPEED_SIZE);
        sp[3] = low ? PC98_Speed(low, 1) : 0;
        sp[4] = low ? PC98_Speed(low, 0) : 0;
    }
    s_active = 0;
    if (g_pc98_video == PC98V_PEGC)
        PEGC_Shutdown();
    else if (g_pc98_video == PC98V_386M)
        M386_Shutdown();
    else if (g_pc98_video == PC98V_16)
        C16_Shutdown();
    else if (g_pc98_video == PC98V_8)
        C8_Shutdown();
    if (M_CheckParm("-copytime")) {
        printf("PC-98: VRAM write %u, RAM write %u, RAM read %u KB/s\n", sp[0], sp[1], sp[2]);
        printf("PC-98: DOS memory write %u, read %u KB/s\n", sp[3], sp[4]);
        printf("PC-98: code %x data %x, stack used %u\n", (unsigned int)PC98_ShutdownGraphics, (unsigned int)backbuffer, PC98_StackUsed());
        printf("PC-98: copy %u tics in %u frames\n", s_copytics, s_frames);
        printf("PC-98: full %u/%u view %u/%u msg %u/%u sbar %u/%u\n", s_ctics[0], s_ccnt[0], s_ctics[1], s_ccnt[1], s_ctics[2], s_ccnt[2], s_ctics[3], s_ccnt[3]);
    }
}

static byte PC98_EndoomChar(byte c)
{
    if (c >= 0x20 && c < 0x7f)
        return c;
    switch (c) {
    case 0xb3:
    case 0xba:
        return '|';
    case 0xc4:
        return '-';
    case 0xcd:
        return '=';
    default:
        break;
    }
    if ((c >= 0xb4 && c <= 0xb9) || (c >= 0xbb && c <= 0xc3) || (c >= 0xc5 && c <= 0xcc) || (c >= 0xce && c <= 0xda))
        return '+';
    return ' ';
}

void PC98_ShowEndoom(byte const *scr)
{
    static byte const grb[8] = {0x00, 0x20, 0x80, 0xa0, 0x40, 0x60, 0xc0, 0xe0};
    unsigned short *ch = (unsigned short *)0xa0000;
    unsigned short *at = (unsigned short *)0xa2000;
    int i;

    for (i = 0; i < 80 * 25; i++)
    {
        byte c = scr[i * 2];
        byte a = scr[i * 2 + 1];
        int fg = (a & 0x0f) == 8 ? 7 : a & 7;
        int bg = (a >> 4) & 7;
        byte t = 0x01 | ((a & 0x80) ? 0x02 : 0);

        if (c == 0xdb || c == 0xb2 || c == 0xb1 || c == 0xdc || c == 0xdf || c == 0xdd || c == 0xde) {
            c = ' ';
            if (fg)
                t |= grb[fg] | 0x04;
            else
                t |= grb[bg] | (bg ? 0x04 : 0);
        } else if (bg) {
            c = PC98_EndoomChar(c);
            t |= grb[bg] | 0x04;
        } else {
            c = PC98_EndoomChar(c);
            t |= grb[fg];
        }
        ch[i] = c;
        at[i] = t;
    }
    printf("\x1b[22;1H");
}

#endif
