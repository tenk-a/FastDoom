// i_pc98.h: FastDoom PC-98 video (PC-9821 PEGC / PC-386M 256 / 16 and 8 color dither)
#ifndef __I_PC98__
#define __I_PC98__

enum
{
    PC98V_NONE,
    PC98V_PEGC,
    PC98V_386M,
    PC98V_16,
    PC98V_8
};

extern int g_pc98_video;

void PC98_CheckFiles(void);
void PC98_Detect(void);
void PC98_InitGraphics(void);
void PC98_DetailTables(void);
void PC98_ShutdownGraphics(void);
void PC98_RunOnHotStack(void (*func)(void));
void PC98_ShowEndoom(byte const *scr);

#endif
