// ns_pc98.c: FastDoom PC-98 digital sound effects (OPN SSG volume / buzzer PWM)
// Part of the FastDoom PC-98 port. GPL v2 (same as FastDoom).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <conio.h>

#include "doomdef.h"
#include "i_sound.h"
#include "m_misc.h"
#include "ns_inter.h"
#include "ns_pwm.h"
#include "ns_muldf.h"
#include "z_zone.h"
#include "w_wad.h"
#include "ns_pc98.h"

#if defined(PC98)

#define STACK_SIZE 4096
#define SSG_RANGE 10240
#define GLITCH_DIV 50
#define BEEP_RATE 16000
#define OPN_RATE 11025
#define OPN_RATE_386 8000
#define EV_CHAIN 1
#define EV_MIX 2

int g_pc98s_rate = OPN_RATE_386;

static unsigned short s_ds;
static unsigned short s_old_ss;
static unsigned long s_old_esp;
static unsigned long s_chain;
static unsigned long s_vec;
static unsigned long s_play;
static long s_ts_count = 0x10000L;
static long s_acc;
static long s_count;
static int s_on;
static int s_busy;
static int s_pending;
static int s_quiet;
static long s_left;
static long s_span;
static long s_down;
static int s_page;
static int s_pages;
static unsigned char *s_base;
static unsigned char *s_ptr;
static unsigned long s_port;
static unsigned short s_last;
static unsigned char s_mixer;
static unsigned long s_ssg[256];
static unsigned char s_beep[256];
static unsigned char s_stack[STACK_SIZE];

int MV_Idle(void);
void MV_ServiceVoc(void);

extern unsigned short GetDS98(void);
#pragma aux GetDS98 = \
    "mov ax,ds" value[ax];

extern unsigned short GetCS98(void);
#pragma aux GetCS98 = \
    "mov ax,cs" value[ax];

extern int Is386(void);
#pragma aux Is386 = \
    "pushfd" \
    "pop eax" \
    "mov edx,eax" \
    "xor eax,40000h" \
    "push eax" \
    "popfd" \
    "pushfd" \
    "pop eax" \
    "push edx" \
    "popfd" \
    "xor eax,edx" \
    "shr eax,18" \
    "and eax,1" \
    "xor eax,1" value[eax] modify[edx];

static void PC98S_SetPit0(long count)
{
    outp(0x77, 0x34);
    outp(0x71, count);
    outp(0x71, count >> 8);
}

static long PC98S_Elapsed(void)
{
    long left;

    outp(0x77, 0x00);
    left = inp(0x71);
    left |= (long)inp(0x71) << 8;
    left = s_ts_count - left;
    return left > 0 ? left : 0;
}

static long PC98S_Clock(void)
{
    return (*(unsigned char *)0x501 & 0x80) ? 1996800L : 2457600L;
}

static void SSG_Write(int reg, int val)
{
    outp(s_port, reg);
    outp(0x5f, 0);
    outp(s_port + 2, val);
    outp(0x5f, 0);
}

static int SSG_Read(int reg)
{
    outp(s_port, reg);
    outp(0x5f, 0);
    return inp(s_port + 2);
}

static void SSG_Level(int x)
{
    unsigned long v = s_ssg[x];

    SSG_Write(8, v & 0xff);
    SSG_Write(9, (v >> 8) & 0xff);
    SSG_Write(10, (v >> 16) & 0xff);
    s_last = v;
}

static void Wait_60us(void)
{
    int i;

    for (i = 0; i < 100; i++)
        outp(0x5f, 0);
}

static void PC98S_SetSpan(void)
{
    long n = (s_ts_count - s_acc + s_count - 1) / s_count;

    if (n < 1)
        n = 1;
    if (n > s_left)
        n = s_left;
    s_span = n;
    s_down = n;
}

static int PC98S_Event(void)
{
    int todo = 0;

    s_acc += s_span * s_count;
    s_left -= s_span;
    if (s_acc >= s_ts_count) {
        s_acc -= s_ts_count;
        todo |= EV_CHAIN;
    }
    if (s_left <= 0) {
        s_left = MixBufferSize;
        s_page++;
        if (s_page >= s_pages) {
            s_page = 0;
            s_ptr = s_base;
        }
        s_pending++;
        if (!s_busy) {
            s_busy = 1;
            todo |= EV_MIX;
        }
    }
    PC98S_SetSpan();
    return todo;
}

static void PC98S_Start(void)
{
    unsigned flags;

    if (!s_port) {
        outp(0x77, 0x50);
        outp(0x73, s_beep[128]);
        outp(0x37, 0x06);
    }
    flags = DisableInterrupts();
    s_quiet = 0;
    s_acc += PC98S_Elapsed();
    s_left = MixBufferSize;
    s_ptr = s_base + s_page * MixBufferSize;
    PC98S_SetSpan();
    s_on = 1;
    s_vec = s_play;
    PC98S_SetPit0(s_count);
    RestoreInterrupts(flags);
}

static void PC98S_Stop(void)
{
    unsigned flags = DisableInterrupts();

    if (s_on) {
        s_on = 0;
        s_vec = s_chain;
        s_acc += (s_span - s_down) * s_count;
        if (s_acc >= s_ts_count)
            s_acc = s_ts_count - 1;
        PC98S_SetPit0(s_ts_count);
        if (!s_port)
            outp(0x37, 0x07);
    }
    RestoreInterrupts(flags);
}

static void PC98S_Mix(void)
{
    if (!s_on)
        return;
    MV_ServiceVoc();
    if (!MV_Idle())
        s_quiet = 0;
    else if (++s_quiet >= 2)
        PC98S_Stop();
}

static void __declspec(naked) PC98S_EventIsr(void)
{
    _asm {
        push ebx
        push ecx
        push esi
        push edi
        push ebp
        push es
        mov ax, ds
        mov es, ax
        cld
        call PC98S_Event
        mov ebx, eax
        test ebx, EV_CHAIN
        jz eoi
        pushfd
        push cs
        call dword ptr s_chain
        jmp mix
    eoi:
        mov al, 0x20
        out 0x00, al
    mix:
        test ebx, EV_MIX
        jz done
        mov ax, ds
        mov s_old_ss, ss
        mov s_old_esp, esp
        mov ss, ax
        mov esp, offset s_stack + STACK_SIZE - 16
    again:
        sti
        call PC98S_Mix
        cli
        dec s_pending
        jnz again
        mov s_busy, 0
        mov ss, s_old_ss
        mov esp, s_old_esp
    done:
        pop es
        pop ebp
        pop edi
        pop esi
        pop ecx
        pop ebx
        pop edx
        pop eax
        pop ds
        iretd
    }
}

static void __declspec(naked) PC98S_SsgIsr(void)
{
    _asm {
        push ds
        push eax
        push edx
        mov ds, word ptr cs:s_ds
        mov edx, s_ptr
        movzx eax, byte ptr [edx]
        inc edx
        mov s_ptr, edx
        mov eax, s_ssg[eax*4]
        mov edx, s_port
        cmp ax, s_last
        jne other
    chc:
        shr eax, 16
        add edx, 2
        out dx, al
        dec s_down
        jz event
        mov al, 0x20
        out 0x00, al
        pop edx
        pop eax
        pop ds
        iretd
    event:
        jmp PC98S_EventIsr
    other:
        push eax
        cmp al, byte ptr s_last
        mov s_last, ax
        je chb
        mov al, 8
        out dx, al
        out 0x5f, al
        mov al, [esp]
        add edx, 2
        out dx, al
        sub edx, 2
    chb:
        mov al, 9
        out dx, al
        out 0x5f, al
        mov al, ah
        add edx, 2
        out dx, al
        sub edx, 2
        mov al, 10
        out dx, al
        out 0x5f, al
        pop eax
        jmp chc
    }
}

static void __declspec(naked) PC98S_BeepIsr(void)
{
    _asm {
        push ds
        push eax
        push edx
        mov ds, word ptr cs:s_ds
        mov edx, s_ptr
        movzx eax, byte ptr [edx]
        inc edx
        mov s_ptr, edx
        mov al, s_beep[eax]
        out 0x73, al
        dec s_down
        jz event
        mov al, 0x20
        out 0x00, al
        pop edx
        pop eax
        pop ds
        iretd
    event:
        jmp PC98S_EventIsr
    }
}

static void __declspec(naked) PC98S_Isr(void)
{
    _asm {
        jmp dword ptr cs:s_vec
    }
}

void PC98S_HookTimer(void (__interrupt __far *chain)(void))
{
    s_ds = GetDS98();
    s_chain = FP_OFF(chain);
    s_vec = s_chain;
    _dos_setvect(0x08, (void (__interrupt __far *)(void))MK_FP(GetCS98(), (unsigned)PC98S_Isr));
}

void PC98S_SetTimer(long count)
{
    s_ts_count = count;
    if (!s_on)
        PC98S_SetPit0(count);
}

void PC98S_Wake(void)
{
    if (!s_base || s_on)
        return;
    MV_ServiceVoc();
    MV_ServiceVoc();
    s_page = (s_page + 2) % s_pages;
    PC98S_Start();
}

static int PC98S_Resample(unsigned char *data, int size)
{
    unsigned char *src = data + 24;
    unsigned char *dst = src;
    unsigned long rate = data[2] | (data[3] << 8);
    unsigned long len = *(unsigned long *)(data + 4);
    unsigned long step, half, recip, pos, sum, last, now, n, i, k;

    if (size <= 72 || data[0] != 3 || data[1] != 0 || rate <= g_pc98s_rate || len <= 48 || len > size - 8)
        return size;
    step = (rate << 8) / g_pc98s_rate;
    half = step >> 1;
    recip = (1UL << 20) / step;
    n = ((len - 32) << 8) / step;
    pos = 0;
    sum = 0;
    last = 0;
    k = 0;
    for (i = 0; i < n; i++) {
        pos += step;
        for (; k < pos >> 8; k++)
            sum += *src++;
        now = (sum << 8) + *src * (pos & 0xff);
        *dst++ = ((now - last + half) * recip) >> 20;
        last = now;
    }
    data[2] = g_pc98s_rate;
    data[3] = g_pc98s_rate >> 8;
    *(unsigned long *)(data + 4) = n + 32;
    return n + 40;
}

void *PC98S_CacheSfx(int lump, unsigned char tag, unsigned char *src)
{
    unsigned char *buf = NULL;
    void *ptr = lumpcache[lump];
    int size = W_LumpLength(lump);

    if (ptr) {
        Z_ChangeTag(ptr, tag);
        return ptr;
    }
    if (!src) {
        src = buf = Z_MallocUnowned(size, PU_STATIC);
        W_ReadLump(lump, buf);
    }
    size = PC98S_Resample(src, size);
    ptr = Z_Malloc(size, tag, &lumpcache[lump]);
    memcpy(ptr, src, size);
    if (buf)
        Z_Free(buf);
    return ptr;
}

static short const s_lev[16] = {0, 32, 45, 64, 91, 128, 181, 256, 362, 512, 724, 1024, 1448, 2048, 2896, 4096};

static long SSG_Over(int p, int u, int v)
{
    long d = 0;

    if (p < u && p < v)
        d = (u < v ? u : v) - p;
    else if (p > u && p > v)
        d = p - (u > v ? u : v);
    return d * d;
}

static long SSG_Glitch(int const *p, int const *q)
{
    int u = p[0] + p[1] + p[2];
    int v = q[0] + q[1] + q[2];

    return SSG_Over(q[0] + p[1] + p[2], u, v) + SSG_Over(q[0] + q[1] + p[2], u, v);
}

static void SSG_Choose(int x, int *prev)
{
    int t = x * SSG_RANGE / 255;
    long best = 0x7fffffff;
    int limit, a, b, c;
    int now[3], sel[3];

    for (limit = 200; best == 0x7fffffff; limit *= 2) {
        for (a = 0; a < 16; a++) {
            now[0] = s_lev[a];
            if (now[0] * 3 < t - limit || now[0] > t + limit)
                continue;
            for (b = 0; b <= a; b++) {
                now[1] = s_lev[b];
                if (now[0] + now[1] * 2 < t - limit || now[0] + now[1] > t + limit)
                    continue;
                for (c = 0; c <= b; c++) {
                    long d;

                    now[2] = s_lev[c];
                    d = now[0] + now[1] + now[2] - t;
                    if (d < -limit || d > limit)
                        continue;
                    d = d * d * GLITCH_DIV;
                    if (prev[0] >= 0 && d < best)
                        d += SSG_Glitch(prev, now) + SSG_Glitch(now, prev);
                    if (d < best) {
                        best = d;
                        sel[0] = now[0];
                        sel[1] = now[1];
                        sel[2] = now[2];
                        s_ssg[x] = a | (b << 8) | ((unsigned long)c << 16);
                    }
                }
            }
        }
    }
    prev[0] = sel[0];
    prev[1] = sel[1];
    prev[2] = sel[2];
}

static void SSG_MakeTable(void)
{
    int up[3], dn[3];
    int x;

    up[0] = -1;
    SSG_Choose(128, up);
    dn[0] = up[0];
    dn[1] = up[1];
    dn[2] = up[2];
    for (x = 129; x < 256; x++)
        SSG_Choose(x, up);
    for (x = 127; x >= 0; x--)
        SSG_Choose(x, dn);
}

static unsigned long SSG_Find(void)
{
    static unsigned short const ports[2] = {0x188, 0x088};
    int i;

    for (i = 0; i < 2; i++) {
        int old, ok;

        s_port = ports[i];
        if (inp(s_port) == 0xff)
            continue;
        old = SSG_Read(0);
        SSG_Write(0, 0x5a);
        ok = SSG_Read(0) == 0x5a;
        SSG_Write(0, 0xa5);
        ok = ok && SSG_Read(0) == 0xa5;
        SSG_Write(0, old);
        if (ok)
            return s_port;
    }
    return 0;
}

int PC98S_Detect(void)
{
    s_port = 0;
    if (M_CheckParm("-pcspk"))
        return snd_PC;
    if (!M_CheckParm("-beep"))
        s_port = SSG_Find();
    return snd_PCPWM;
}

int PCSpeaker_PWM_Init(int soundcard)
{
    long clock = PC98S_Clock();
    int rate = BEEP_RATE;
    int i, p;

    if (s_port)
        rate = Is386() ? OPN_RATE_386 : OPN_RATE;
    p = M_CheckParm("-sndrate");
    if (p && p < myargc - 1) {
        rate = atoi(myargv[p + 1]);
        if (rate < 4000)
            rate = 4000;
        if (rate > 22050)
            rate = 22050;
    }
    s_play = s_port ? (unsigned long)PC98S_SsgIsr : (unsigned long)PC98S_BeepIsr;
    s_count = clock / rate;
    g_pc98s_rate = clock / s_count;

    if (s_port) {
        printf("PC-98: sound effects by OPN SSG, %d Hz\n", g_pc98s_rate);
        SSG_MakeTable();
        s_mixer = SSG_Read(7);
        for (i = 8; i <= 10; i++)
            SSG_Write(i, 0);
        SSG_Write(7, 0xbf);
        for (i = 0; i <= 128; i++) {
            SSG_Level(i);
            Wait_60us();
        }
    } else {
        int width = s_count < 256 ? s_count : 256;

        printf("PC-98: sound effects by buzzer, %d Hz\n", g_pc98s_rate);
        for (i = 0; i < 256; i++)
            s_beep[i] = 1 + i * (width - 3) / 255;
    }
    return PCSpeaker_PWM_Ok;
}

int PCSpeaker_PWM_BeginBufferedPlayback(char *BufferStart, int BufferSize, int NumDivisions, void (*CallBackFunc)(void))
{
    s_base = (unsigned char *)BufferStart;
    s_pages = NumDivisions;
    s_page = 0;
    return PCSpeaker_PWM_Ok;
}

void PCSpeaker_PWM_StopPlayback(void)
{
    PC98S_Stop();
    s_base = NULL;
}

void PCSpeaker_PWM_Shutdown(void)
{
    int i;

    PCSpeaker_PWM_StopPlayback();
    if (s_port) {
        for (i = 128; i >= 0; i--) {
            SSG_Level(i);
            Wait_60us();
        }
        SSG_Write(7, s_mixer);
    } else {
        long count = PC98S_Clock() / 2000;

        outp(0x37, 0x07);
        outp(0x77, 0x76);
        outp(0x73, count);
        outp(0x73, count >> 8);
    }
}

#endif
