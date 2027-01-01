// lesplit: move the first part (hot) of the code and data objects of an LE
//          executable to objects of their own, for DOS/32A to load below 640KB
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned int  u32;

enum { PAGE = 4096, MAX_OBJ = 16 };

typedef struct {
    u32 size;
    u32 flags;
    u32 first;
    u32 pages;
    u32 stored;
    u8* data;
} obj_t;

typedef struct {
    u32 obj;
    u32 off;
    u32 type;
    u32 tobj;
    u32 toff;
} fix_t;

typedef struct {
    u8*    file;
    u32    size;
    u32    le;
    u32    objn;
    obj_t  obj[MAX_OBJ];
    fix_t* fix;
    u32    fixn;
    u32    eobj;
    u32    eip;
    u32    sobj;
    u32    esp;
} le_t;

typedef struct {
    u8* p;
    u32 n;
    u32 cap;
} buf_t;

static void die(char const* msg, char const* arg)
{
    fprintf(stderr, "lesplit: %s %s\n", msg, arg);
    exit(1);
}

static u32 get2(u8 const* p) { return p[0] | p[1] << 8; }
static u32 get4(u8 const* p) { return get2(p) | get2(p + 2) << 16; }

static void put4(u8* p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
    p[3] = (u8)(v >> 24);
}

static void* xalloc(size_t n)
{
    void* p = calloc(1, n ? n : 1);
    if (!p)
        die("no memory", "");
    return p;
}

static void add(buf_t* b, void const* p, u32 n)
{
    if (b->n + n > b->cap) {
        b->cap = (b->n + n) * 2;
        b->p = (u8*)realloc(b->p, b->cap);
        if (!b->p)
            die("no memory", "");
    }
    memcpy(b->p + b->n, p, n);
    b->n += n;
}

static void add4(buf_t* b, u32 v)
{
    u8 t[4];
    put4(t, v);
    add(b, t, 4);
}

static int fix_cmp(void const* a, void const* b)
{
    fix_t const* x = (fix_t const*)a;
    fix_t const* y = (fix_t const*)b;
    if (x->obj != y->obj)
        return x->obj < y->obj ? -1 : 1;
    return x->off < y->off ? -1 : x->off > y->off;
}

static void load_fixups(le_t* le, char const* name)
{
    u8 const* h = le->file + le->le;
    u8 const* tab = h + get4(h + 0x68);
    u8 const* rec = h + get4(h + 0x6c);
    u32 cap = get4(h + 0x30) / 5 + 1;
    u32 i, pg, n = 0;

    le->fix = (fix_t*)xalloc(cap * sizeof(fix_t));
    for (i = 0; i < le->objn; i++) {
        for (pg = 0; pg < le->obj[i].pages; pg++) {
            u32 k = le->obj[i].first - 1 + pg;
            u8 const* p = rec + get4(tab + k * 4);
            u8 const* e = rec + get4(tab + k * 4 + 4);
            while (p < e) {
                fix_t f;
                u32 fl = p[1];
                f.type = p[0];
                if ((f.type != 7 && f.type != 8) || (fl & ~0x50u))
                    die("unknown fixup in", name);
                f.obj = i;
                f.off = pg * PAGE + (u32)(int)(short)get2(p + 2);
                p += 4;
                f.tobj = (fl & 0x40) ? get2(p) : p[0];
                f.tobj--;
                p += (fl & 0x40) ? 2 : 1;
                f.toff = (fl & 0x10) ? get4(p) : get2(p);
                p += (fl & 0x10) ? 4 : 2;
                le->fix[n++] = f;
            }
        }
    }
    qsort(le->fix, n, sizeof(fix_t), fix_cmp);
    for (i = 0; i < n; i++) {
        if (i == 0 || fix_cmp(&le->fix[i], &le->fix[i - 1]) != 0)
            le->fix[le->fixn++] = le->fix[i];
    }
}

static void load_le(le_t* le, char const* name)
{
    FILE* fp = fopen(name, "rb");
    u8 const* h;
    u32 i, pos, last;

    if (!fp)
        die("cannot open", name);
    fseek(fp, 0, SEEK_END);
    le->size = (u32)ftell(fp);
    rewind(fp);
    le->file = (u8*)xalloc(le->size);
    if (fread(le->file, 1, le->size, fp) != le->size)
        die("cannot read", name);
    fclose(fp);
    le->le = get4(le->file + 0x3c);
    if (le->le + 0xa8 > le->size || memcmp(le->file + le->le, "LE", 2) != 0)
        die("not an LE file:", name);
    h = le->file + le->le;
    le->objn = get4(h + 0x44);
    if (le->objn >= MAX_OBJ)
        die("too many objects in", name);
    pos = get4(h + 0x80);
    last = get4(h + 0x2c);
    for (i = 0; i < le->objn; i++) {
        u8 const* t = h + get4(h + 0x40) + i * 24;
        obj_t* o = &le->obj[i];
        u32 n;
        o->size = get4(t);
        o->flags = get4(t + 8);
        o->first = get4(t + 12);
        o->pages = get4(t + 16);
        n = o->pages * PAGE;
        if (i == le->objn - 1 && n)
            n -= PAGE - last;
        if (pos + n > le->size)
            die("short file:", name);
        o->data = (u8*)xalloc((o->size + PAGE * 2) & ~(PAGE - 1u));
        memcpy(o->data, le->file + pos, n < o->size ? n : o->size);
        pos += o->pages * PAGE;
    }
    load_fixups(le, name);
    le->eobj = get4(h + 0x18) - 1;
    le->eip = get4(h + 0x1c);
    le->sobj = get4(h + 0x20) - 1;
    le->esp = get4(h + 0x24);
}

static u32 find_object(le_t const* le, u32 code, char const* name)
{
    u32 i, r = MAX_OBJ;
    for (i = 0; i < le->objn; i++) {
        if ((le->obj[i].flags & 4) == code) {
            if (r != MAX_OBJ)
                die("more than one code or data object in", name);
            r = i;
        }
    }
    if (r == MAX_OBJ)
        die("no code or data object in", name);
    return r;
}

// a: hot + cold, b: hot + pad + cold.  A relative call between hot and cold is
// a dword that differs by the pad size.
static void add_cross_calls(le_t* a, le_t const* b, u32 code, u32 split, u32 pad)
{
    u8 const* p = a->obj[code].data;
    u8 const* q = b->obj[code].data;
    u32 size = a->obj[code].size;
    u8* used = (u8*)xalloc(size + 8);
    u32 cap = a->fixn;
    u32 i, n = 0;

    for (i = 0; i < a->fixn; i++) {
        if (a->fix[i].obj == code)
            memset(used + a->fix[i].off, 1, 4);
    }
    for (i = 0; i < size; i++) {
        u32 j = i < split ? i : i + pad;
        u32 s, d, t;
        if (used[i] || p[i] == q[j])
            continue;
        if (i < 2 || used[i - 2] || used[i - 1])
            die("unexpected difference", "");
        s = i - 2;
        if ((s < split) != (s + 3 < split))
            die("a call on the split point", "");
        j = s < split ? s : s + pad;
        d = get4(p + s);
        t = s + 4 + d;
        if (get4(q + j) - d != (s < split ? pad : 0u - pad)
            || t >= size || (t < split) == (s < split))
            die("unexpected difference", "");
        if (a->fixn == cap) {
            cap = cap * 2 + 256;
            a->fix = (fix_t*)realloc(a->fix, cap * sizeof(fix_t));
            if (!a->fix)
                die("no memory", "");
        }
        a->fix[a->fixn].obj = code;
        a->fix[a->fixn].off = s;
        a->fix[a->fixn].type = 8;
        a->fix[a->fixn].tobj = code;
        a->fix[a->fixn].toff = t;
        a->fixn++;
        memset(used + s, 1, 4);
        n++;
    }
    free(used);
    printf("lesplit: %u calls between the parts\n", n);
}

static void move_addr(u32* obj, u32* off, u32 from, u32 split, u32 to)
{
    if (*obj == from && *off < split) {
        *obj = to;
        return;
    }
    if (*obj == from)
        *off -= split;
    if (*obj >= to)
        ++*obj;
}

static void split_object(le_t* le, u32 from, u32 split, u32 to)
{
    obj_t hot = le->obj[from];
    u32 i;

    if (to > from || split >= hot.size)
        die("bad split point", "");
    hot.size = split;
    hot.data = (u8*)xalloc((split + PAGE * 2) & ~(PAGE - 1u));
    memcpy(hot.data, le->obj[from].data, split);
    le->obj[from].size -= split;
    le->obj[from].data += split;
    memmove(&le->obj[to + 1], &le->obj[to], (le->objn - to) * sizeof(obj_t));
    le->obj[to] = hot;
    le->objn++;
    for (i = 0; i < le->fixn; i++) {
        move_addr(&le->fix[i].obj, &le->fix[i].off, from, split, to);
        move_addr(&le->fix[i].tobj, &le->fix[i].toff, from, split, to);
    }
    qsort(le->fix, le->fixn, sizeof(fix_t), fix_cmp);
    move_addr(&le->eobj, &le->eip, from, split, to);
    if (le->sobj == from && le->esp <= split)
        die("the stack is in the hot part", "");
    move_addr(&le->sobj, &le->esp, from, split, to);
}

static void add_fixups(le_t const* le, buf_t* tab, buf_t* rec)
{
    u32 i, pg, n = 0;

    for (i = 0; i < le->objn; i++) {
        for (pg = 0; pg < le->obj[i].pages; pg++) {
            add4(tab, rec->n);
            while (n < le->fixn && le->fix[n].obj == i && le->fix[n].off / PAGE == pg) {
                fix_t const* f = &le->fix[n++];
                u32 off = f->off % PAGE;
                u8 r[5];
                r[0] = (u8)f->type;
                r[1] = 0x10;
                r[2] = (u8)off;
                r[3] = (u8)(off >> 8);
                r[4] = (u8)(f->tobj + 1);
                add(rec, r, 5);
                add4(rec, f->toff);
            }
        }
    }
    if (n != le->fixn)
        die("a fixup outside the stored pages", "");
    add4(tab, rec->n);
}

static void low_first(u8* stub, u32 size)
{
    u32 i;
    for (i = 0; i + 24 < size; i++) {
        if (memcmp(stub + i, "ID32", 4) == 0) {
            stub[i + 20] &= 0xcf;
            return;
        }
    }
    die("no DOS/32A configuration (stub32c) in the stub", "");
}

static void save_le(le_t* le, char const* name)
{
    static u8 const zero[PAGE];
    u8 const* h = le->file + le->le;
    u8 hd[0xb0];
    buf_t out = {0}, objs = {0}, map = {0}, tab = {0}, rec = {0}, names = {0};
    u32 i, k, page = 0, last = PAGE;
    FILE* fp;

    memset(hd, 0, sizeof(hd));
    memcpy(hd, h, 0xa8);
    for (i = 0; i < le->objn; i++) {
        obj_t* o = &le->obj[i];
        u32 n = o->size;
        while (n && o->data[n - 1] == 0)
            n--;
        for (k = 0; k < le->fixn; k++) {
            if (le->fix[k].obj == i && le->fix[k].off + 4 > n)
                n = le->fix[k].off + 4;
        }
        if (n == 0)
            n = 1;
        o->stored = n;
        o->pages = (n + PAGE - 1) / PAGE;
        o->first = page + 1;
        add4(&objs, o->size);
        add4(&objs, (i + 1) << 20);
        add4(&objs, o->flags);
        add4(&objs, o->first);
        add4(&objs, o->pages);
        add4(&objs, 0);
        for (k = 0; k < o->pages; k++) {
            u8 e[4];
            page++;
            e[0] = (u8)(page >> 16);
            e[1] = (u8)(page >> 8);
            e[2] = (u8)page;
            e[3] = 0;
            add(&map, e, 4);
        }
        last = n - (o->pages - 1) * PAGE;
    }
    add_fixups(le, &tab, &rec);
    add(&names, h + get4(h + 0x58), get4(h + 0x5c) - get4(h + 0x58));
    if (names.n == 0)
        add(&names, zero, 1);

    put4(hd + 0x14, page);
    put4(hd + 0x18, le->eobj + 1);
    put4(hd + 0x1c, le->eip);
    put4(hd + 0x20, le->sobj + 1);
    put4(hd + 0x24, le->esp);
    put4(hd + 0x2c, last);
    put4(hd + 0x30, tab.n + rec.n);
    put4(hd + 0x40, sizeof(hd));
    put4(hd + 0x44, le->objn);
    put4(hd + 0x48, sizeof(hd) + objs.n);
    k = sizeof(hd) + objs.n + map.n;
    put4(hd + 0x50, k);
    put4(hd + 0x58, k);
    put4(hd + 0x5c, k + names.n);
    k += names.n + 1;
    put4(hd + 0x38, k - sizeof(hd));
    put4(hd + 0x68, k);
    put4(hd + 0x6c, k + tab.n);
    k += tab.n + rec.n;
    put4(hd + 0x70, k);
    put4(hd + 0x74, 0);
    put4(hd + 0x78, k);
    k = (le->le + k + 15) & ~15u;
    put4(hd + 0x80, k);
    put4(hd + 0x84, 0);
    put4(hd + 0x88, 0);
    put4(hd + 0x8c, 0);
    put4(hd + 0x94, le->sobj + 1);
    put4(hd + 0x98, 0);
    put4(hd + 0x9c, 0);

    low_first(le->file, le->le);
    add(&out, le->file, le->le);
    add(&out, hd, sizeof(hd));
    add(&out, objs.p, objs.n);
    add(&out, map.p, map.n);
    add(&out, names.p, names.n);
    add(&out, zero, 1);
    add(&out, tab.p, tab.n);
    if (rec.n)
        add(&out, rec.p, rec.n);
    add(&out, zero, k - out.n);
    for (i = 0; i < le->objn; i++) {
        obj_t const* o = &le->obj[i];
        add(&out, o->data, o->stored);
        if (i < le->objn - 1)
            add(&out, zero, o->pages * PAGE - o->stored);
        printf("lesplit: object %u  %7u bytes, %7u in the file\n", i + 1, o->size, o->stored);
    }
    fp = fopen(name, "wb");
    if (!fp || fwrite(out.p, 1, out.n, fp) != out.n || fclose(fp) != 0)
        die("cannot write", name);
}

static u32 seg_offset(char const* map, char const* name)
{
    char line[256];
    char seg[64], cls[64], grp[64];
    unsigned int o, off;
    FILE* fp = fopen(map, "r");

    if (!fp)
        die("cannot open", map);
    while (fgets(line, sizeof(line), fp)) {
        if (sscanf(line, "%63s %63s %63s %x:%x", seg, cls, grp, &o, &off) == 5
            && strcmp(seg, name) == 0) {
            fclose(fp);
            return off;
        }
    }
    fprintf(stderr, "lesplit: segment %s: ", name);
    die("not in", map);
    return 0;
}

int main(int argc, char* argv[])
{
    static le_t a, b;
    u32 code, data, split, dsplit, pad;

    if (argc != 6) {
        printf("usage> lesplit OUT.EXE IN.EXE IN.MAP PAD.EXE PAD.MAP\n"
               "  IN.EXE   hot code before BEGTEXT, hot data before CONST\n"
               "  PAD.EXE  the same with 64KB x n of code just before BEGTEXT\n"
               "  The stub is stub32c.\n");
        return 1;
    }
    load_le(&a, argv[2]);
    load_le(&b, argv[4]);
    code = find_object(&a, 4, argv[2]);
    data = find_object(&a, 0, argv[2]);
    split = seg_offset(argv[3], "BEGTEXT");
    dsplit = seg_offset(argv[3], "CONST");
    pad = seg_offset(argv[5], "BEGTEXT") - split;
    if (split == 0 || pad == 0 || (pad & 0xffff) || find_object(&b, 4, argv[4]) != code || data > code
        || a.fixn != b.fixn || a.obj[code].size + pad != b.obj[code].size)
        die("the two files do not match", "");
    add_cross_calls(&a, &b, code, split, pad);
    split_object(&a, code, split, 0);
    split_object(&a, data + 1, dsplit, 1);
    save_le(&a, argv[1]);
    return 0;
}
