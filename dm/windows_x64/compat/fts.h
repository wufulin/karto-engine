// Minimal depth-first file traversal for archive overlays. Do not follow junctions.
#pragma once
#include <dirent.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

enum { FTS_LOGICAL = 1, FTS_NOCHDIR = 2, FTS_D, FTS_F, FTS_SKIP };
typedef struct { char *fts_path, *fts_name; int fts_info, fts_level; } FTSENT;
typedef struct dm_walk_dir {
    struct dm_walk_dir *parent;
    DIR *dir;
    char *path;
} dm_walk_dir;
typedef struct { dm_walk_dir *top; FTSENT entry; } FTS;
int dm_win_reparse_point(const char *path);

static int dm_walk_push(FTS *f, char *path) {
    dm_walk_dir *d = calloc(1, sizeof *d);
    if (!d || !path || !(d->dir = opendir(path))) { free(d); free(path); return 0; }
    d->path = path; d->parent = f->top; f->top = d;
    return 1;
}
static void dm_walk_pop(FTS *f) {
    dm_walk_dir *d = f->top;
    f->top = d->parent;
    closedir(d->dir); free(d->path); free(d);
}
static FTS *fts_open(char **roots, int flags, void *cmp) {
    FTS *f = calloc(1, sizeof *f);
    if (f && !dm_walk_push(f, strdup(roots[0]))) { free(f); return NULL; }
    return f;
}
static FTSENT *fts_read(FTS *f) {
    free(f->entry.fts_path); f->entry.fts_path = NULL;
    while (f->top) {
        struct dirent *e = readdir(f->top->dir);
        if (!e) { dm_walk_pop(f); continue; }
        if (e->d_name[0] == '.') continue;
        size_t len = strlen(f->top->path) + strlen(e->d_name) + 2;
        char *p = malloc(len);
        if (!p) return NULL;
        snprintf(p, len, "%s/%s", f->top->path, e->d_name);
        struct stat st;
        if (dm_win_reparse_point(p) || stat(p, &st)) { free(p); continue; }
        if (S_ISDIR(st.st_mode)) { dm_walk_push(f, p); continue; }
        if (!S_ISREG(st.st_mode)) { free(p); continue; }
        f->entry = (FTSENT){p, strrchr(p, '/') + 1, FTS_F, 1};
        return &f->entry;
    }
    return NULL;
}
// Directories (including hidden ones) are handled internally before yielding files.
static int fts_set(FTS *f, FTSENT *e, int op) { return -1; }
static int fts_close(FTS *f) {
    while (f->top) dm_walk_pop(f);
    free(f->entry.fts_path); free(f); return 0;
}
