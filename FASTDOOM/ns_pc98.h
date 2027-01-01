// ns_pc98.h: FastDoom PC-98 digital sound effects (OPN SSG volume / buzzer PWM)
#ifndef __NS_PC98__
#define __NS_PC98__

extern int g_pc98s_rate;

int PC98S_Detect(void);
void PC98S_HookTimer(void (__interrupt __far *chain)(void));
void PC98S_SetTimer(long count);
void PC98S_Wake(void);
void *PC98S_CacheSfx(int lump, unsigned char tag, unsigned char *src);

#endif
