// w_pc98.c: FastDoom PC-98 level precache (one pass in WAD order, with sounds and weapons)
// Part of the FastDoom PC-98 port. GPL v2 (same as FastDoom).

#include <string.h>

#include "doomtype.h"
#include "doomdef.h"
#include "doomstat.h"
#include "d_player.h"
#include "info.h"
#include "sounds.h"
#include "i_sound.h"
#include "z_zone.h"
#include "w_wad.h"
#include "p_local.h"
#include "r_local.h"
#include "i_pc98.h"
#include "ns_pc98.h"
#include "w_pc98.h"

#if defined(PC98)

#define RUN_SIZE 32768
#define RUN_GAP 2048
#define RUN_ALIGN 512

#define MARK_LEVEL 1
#define MARK_EXTRA 2
#define MARK_SFX 4

visplane_t visplanes[128];
short openings[SCREENWIDTH * 64];

typedef struct {
    byte weapon;
    byte pickup;
    byte sprite[4];
    byte sfx[4];
} weaponuse_t;

typedef struct {
    byte type;
    byte missile;
    byte drop;
} monsteruse_t;

static weaponuse_t const s_weapons[] = {
    {wp_shotgun, SPR_SHOT, {SPR_SHTG, SPR_SHTF}, {sfx_shotgn, sfx_sgcock}},
    {wp_chaingun, SPR_MGUN, {SPR_CHGG, SPR_CHGF}, {0}},
    {wp_missile, SPR_LAUN, {SPR_MISG, SPR_MISF, SPR_MISL}, {sfx_rlaunc, sfx_barexp}},
    {wp_plasma, SPR_PLAS, {SPR_PLSG, SPR_PLSF, SPR_PLSS, SPR_PLSE}, {sfx_plasma, sfx_firxpl}},
    {wp_bfg, SPR_BFUG, {SPR_BFGG, SPR_BFGF, SPR_BFS1, SPR_BFE1}, {sfx_bfg, sfx_rxplod}},
    {wp_chainsaw, SPR_CSAW, {SPR_SAWG}, {sfx_sawup, sfx_sawidl, sfx_sawful, sfx_sawhit}},
    {wp_supershotgun, SPR_SGN2, {SPR_SHT2}, {sfx_dshtgn, sfx_dbopn, sfx_dbload, sfx_dbcls}}
};

static monsteruse_t const s_monsters[] = {
    {MT_POSSESSED, 0, SPR_CLIP},
    {MT_SHOTGUY, 0, SPR_SHOT},
    {MT_CHAINGUY, 0, SPR_MGUN},
    {MT_TROOP, MT_TROOPSHOT, 0},
    {MT_HEAD, MT_HEADSHOT, 0},
    {MT_BRUISER, MT_BRUISERSHOT, 0},
    {MT_KNIGHT, MT_BRUISERSHOT, 0},
    {MT_UNDEAD, MT_TRACER, 0},
    {MT_FATSO, MT_FATSHOT, 0},
    {MT_BABY, MT_ARACHPLAZ, 0},
    {MT_CYBORG, MT_ROCKET, 0}
};

static byte const s_sfx[] = {
    sfx_pistol, sfx_punch, sfx_claw, sfx_plpain, sfx_oof, sfx_noway, sfx_itemup, sfx_wpnup,
    sfx_doropn, sfx_dorcls, sfx_stnmov, sfx_pstart, sfx_pstop, sfx_swtchn, sfx_swtchx, sfx_pldeth,
    sfx_getpow, sfx_telept
};

static byte const s_sfxsets[][2] = {
    {sfx_posit1, sfx_posit3}, {sfx_bgsit1, sfx_bgsit2}, {sfx_podth1, sfx_podth3}, {sfx_bgdth1, sfx_bgdth2}
};

static byte s_run[RUN_SIZE];
static byte *s_mark;

static void Mark_Sprite(int num, byte how)
{
    spritedef_t const *def = &sprites[num];
    int i;
    int k;

    for (i = 0; i < def->numframes; i++)
        for (k = 0; k < 8; k++)
            if (def->spriteframes[i].lump[k] >= 0)
                s_mark[firstspritelump + def->spriteframes[i].lump[k]] |= how;
}

static void Mark_Sfx(int id)
{
    int last = id;
    int i;

    if (!id || snd_SfxDevice == snd_none)
        return;
    for (i = 0; i < sizeof(s_sfxsets) / sizeof(s_sfxsets[0]); i++) {
        if (id >= s_sfxsets[i][0] && id <= s_sfxsets[i][1]) {
            id = s_sfxsets[i][0];
            last = s_sfxsets[i][1];
            break;
        }
    }
    for (; id <= last; id++)
        if (S_sfx[id].lumpnum >= 0)
            s_mark[S_sfx[id].lumpnum] |= MARK_EXTRA | MARK_SFX;
}

static void Mark_TypeSfx(int type)
{
    mobjinfo_t const *info = &mobjinfo[type];

    Mark_Sfx(info->seesound);
    Mark_Sfx(info->attacksound);
    Mark_Sfx(info->painsound);
    Mark_Sfx(info->deathsound);
    Mark_Sfx(info->activesound);
}

static void Mark_Things(void)
{
    static char sprite[NUMSPRITES];
    static char type[NUMMOBJTYPES];
    thinker_t *th;
    int i;
    int k;

    memset(sprite, 0, sizeof(sprite));
    memset(type, 0, sizeof(type));
    for (th = thinkercap.next; th != &thinkercap; th = th->next) {
        if (th->function.acp1 == (actionf_p1)P_MobjThinker || th->function.acp1 == (actionf_p1)P_MobjBrainlessThinker || th->function.acp1 == (actionf_p1)P_MobjTicklessThinker) {
            sprite[((mobj_t *)th)->sprite] = 1;
            type[((mobj_t *)th)->type] = 1;
        }
    }
    for (i = 0; i < NUMSPRITES; i++)
        if (sprite[i])
            Mark_Sprite(i, MARK_LEVEL);

    for (i = 0; i < NUMMOBJTYPES; i++)
        if (type[i])
            Mark_TypeSfx(i);
    for (i = 0; i < sizeof(s_monsters) / sizeof(s_monsters[0]); i++) {
        if (!type[s_monsters[i].type])
            continue;
        if (s_monsters[i].missile) {
            Mark_Sprite(states[mobjinfo[s_monsters[i].missile].spawnstate].sprite, MARK_EXTRA);
            Mark_TypeSfx(s_monsters[i].missile);
        }
        if (s_monsters[i].drop) {
            sprite[s_monsters[i].drop] = 1;
            Mark_Sprite(s_monsters[i].drop, MARK_EXTRA);
        }
    }
    for (i = 0; i < sizeof(s_weapons) / sizeof(s_weapons[0]); i++) {
        if (!sprite[s_weapons[i].pickup] && !players.weaponowned[s_weapons[i].weapon])
            continue;
        for (k = 0; k < 4; k++) {
            if (s_weapons[i].sprite[k])
                Mark_Sprite(s_weapons[i].sprite[k], MARK_EXTRA);
            Mark_Sfx(s_weapons[i].sfx[k]);
        }
    }
    Mark_Sprite(SPR_PUNG, MARK_EXTRA);
    Mark_Sprite(SPR_PISG, MARK_EXTRA);
    Mark_Sprite(SPR_PISF, MARK_EXTRA);
    Mark_Sprite(SPR_PUFF, MARK_EXTRA);
    Mark_Sprite(SPR_BLUD, MARK_EXTRA);
    Mark_Sprite(SPR_TFOG, MARK_EXTRA);
    if (sprite[SPR_BAR1])
        Mark_Sprite(SPR_BEXP, MARK_EXTRA);
    for (i = 0; i < sizeof(s_sfx); i++)
        Mark_Sfx(s_sfx[i]);
}

static int Zone_Room(void)
{
    memblock_t const *first = (memblock_t const *)(s_mark - sizeof(memblock_t));
    memblock_t const *b = first;
    int room = 0;

    do {
        if (!b->user || b->tag >= PU_PURGELEVEL)
            room += b->size;
        b = b->next;
    } while (b != first);
    return room;
}

static int Mark_Total(void)
{
    int total = 0;
    int i;

    for (i = 0; i < numlumps; i++) {
        int size = W_LumpLength(i);

        if (!s_mark[i])
            continue;
        if ((s_mark[i] & MARK_SFX) && g_pc98s_rate <= 11025)
            size /= 2;
        total += size + sizeof(memblock_t);
    }
    return total;
}

static void Cache_Lump(int lump, byte *src)
{
    if (s_mark[lump] & MARK_SFX)
        PC98S_CacheSfx(lump, PU_CACHE, src);
    else if (src)
        memcpy(Z_Malloc(W_LumpLength(lump), PU_CACHE, &lumpcache[lump]), src, W_LumpLength(lump));
    else
        W_CacheLumpNum(lump, PU_CACHE);
}

static void Cache_Marked(void)
{
    int i;
    int j;
    int last;

    for (i = 0; i < numlumps; i++) {
        lumpinfo_t const *l = &lumpinfo[i];
        int start = l->position & ~(RUN_ALIGN - 1);
        int end = l->position + l->size;

        if (!s_mark[i] || lumpcache[i] || l->size <= 0)
            continue;
        if (l->handle == -1 || end - start > RUN_SIZE) {
            Cache_Lump(i, NULL);
            continue;
        }
        last = i;
        for (j = i + 1; j < numlumps; j++) {
            lumpinfo_t const *m = &lumpinfo[j];

            if (m->size <= 0)
                continue;
            if (m->handle != l->handle || m->position < end || m->position - end > RUN_GAP)
                break;
            if (!s_mark[j] || lumpcache[j])
                continue;
            if (m->position + m->size - start > RUN_SIZE)
                break;
            end = m->position + m->size;
            last = j;
        }
        W_ReadBlock(l->handle, start, s_run, end - start);
        for (j = i; j <= last; j++)
            if (s_mark[j] && !lumpcache[j] && lumpinfo[j].size > 0)
                Cache_Lump(j, s_run + lumpinfo[j].position - start);
        i = last;
    }
}

byte *PC98_BeginPrecache(void)
{
    PC98_DetailTables();
    s_mark = Z_MallocUnowned(numlumps, PU_STATIC);
    memset(s_mark, 0, numlumps);
    Mark_Things();
    return s_mark;
}

void PC98_EndPrecache(int composite)
{
    int room = Zone_Room();
    int fits = Mark_Total() + composite <= room / 8 * 7;
    int i;

    if (!fits) {
        for (i = 0; i < numlumps; i++)
            if (!(s_mark[i] & MARK_LEVEL))
                s_mark[i] = 0;
        fits = Mark_Total() + composite <= room / 2;
    }
    if (fits)
        Cache_Marked();
    Z_Free(s_mark);
}

#endif
