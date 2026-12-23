// The game's names, and the list of all its files.
//
// Every name the game meets becomes a number: those in its scripts, those of its files. The numbers are in a tree of 120,000 names, 17
// steps deep; each step is another place in memory, which the Vita's cache doesn't have. A name in capitals is copied to small
// letters first. A file's name is two of them, its beginning and its end ("Money_GameConfig.xml" is "money" and "_gameconfig.xml"), for which
// it is cut up in three copies, each with memory of its own.
// Before the title the game reads the lists of its 1048 packages, 410,000 files, and puts them into one more tree, for which it goes
// through it three times each. That took 6 seconds.
//
// 1. A table in front of the tree of names remembers where a name was found.
// 2. The ways to it without copies: number_of(), number_of_small(), name_file().
// 3. The tree of files, once through it: add_files().
#include "names.h"
#include "../core/log.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// ---- 1. the table ----------------------------------------------------------------------------------------------------------
typedef struct { const char *text; uint32_t length, hash; } Name;
typedef struct { uint32_t tree[4]; Name name; uint32_t number; } NameNode;   // names only come, they never go
enum { NAMES = 1 << 18, TREES = 4 };
static struct { const void *tree; NameNode **table; } g_names[TREES];
static pthread_mutex_t g_names_lock = PTHREAD_MUTEX_INITIALIZER;
typedef NameNode *(*FindName)(void *tree, uint8_t *is_new, const Name *name);
static FindName g_find_name;

static inline NameNode **row_of(NameNode **table, uint32_t hash) { return &table[(hash ^ hash >> 15) % NAMES]; }
static NameNode **table_of(const void *tree) {   // NULL: none yet
    for (int i = 0; i < TREES; i++) if (__atomic_load_n(&g_names[i].tree, __ATOMIC_ACQUIRE) == tree) return g_names[i].table;
    return NULL;
}
static NameNode **new_table(const void *tree) {
    pthread_mutex_lock(&g_names_lock);
    NameNode **table = table_of(tree);
    for (int i = 0; !table && i < TREES; i++) {
        if (g_names[i].tree) continue;
        if (!(table = g_names[i].table = calloc(NAMES, sizeof *table))) break;
        __atomic_store_n(&g_names[i].tree, tree, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_names_lock);
    return table;
}
static inline bool is_it(const NameNode *n, const char *text, uint32_t length, uint32_t hash) {
    return n && n->name.hash == hash && n->name.length == length && !memcmp(n->name.text, text, length);
}

// (the game calls this under the lock of the tree)
static NameNode *find_name(void *tree, uint8_t *is_new, const Name *name) {
    NameNode **table = table_of(tree);
    if (!table) table = new_table(tree);
    NameNode **row = table ? row_of(table, name->hash) : NULL, *n = row ? *row : NULL;
    if (is_it(n, name->text, name->length, name->hash)) { *is_new = 0; return n; }
    n = g_find_name(tree, is_new, name);
    if (row && !*is_new) __atomic_store_n(row, n, __ATOMIC_RELEASE);
    return n;
}

// ---- 2. from a text to its number ---------------------------------------------------------------------------------------
typedef struct { uint32_t a[5], tree; } Pool;    // of names
typedef uint32_t (*NumberOf)(Pool *pool, const char *text, uint32_t length, int keep);                       // keep: the text stays where it is
typedef uint32_t (*NumberOfSmall)(Pool *pool, const char *text, uint32_t length);                            // in small letters
typedef struct { uint32_t name, end; } FileName;
typedef void (*NameFile)(FileName *f, const char *text, int small, int other);
static NumberOf g_number_of;
static NumberOfSmall g_number_of_small;
static NameFile g_name_file;
static Pool **g_pool;
static const uint32_t *g_no_name;

static uint32_t hash_of(const char *s, uint32_t n) {                         // MurmurHash3, as the game has it
    uint32_t h = 0x21453453u, k = 0;
    for (uint32_t left = n; left >= 4; left -= 4, s += 4) {
        memcpy(&k, s, 4);
        k *= 0xcc9e2d51u;
        k = (k << 15 | k >> 17) * 0x1b873593u;
        h ^= k;
        h = (h << 13 | h >> 19) * 5 + 0xe6546b64u;
    }
    if (n & 3) {
        k = (uint8_t)s[0] | (n & 2 ? (uint32_t)(uint8_t)s[1] << 8 : 0) | ((n & 3) == 3 ? (uint32_t)(uint8_t)s[2] << 16 : 0);
        k *= 0xcc9e2d51u;
        h ^= (k << 15 | k >> 17) * 0x1b873593u;
    }
    h ^= n;
    h = (h ^ h >> 16) * 0x85ebca6bu;
    h = (h ^ h >> 13) * 0xc2b2ae35u;
    return h ^ h >> 16;
}

static uint32_t number_of(Pool *pool, const char *text, uint32_t length, int keep) {
    NameNode **table = length && *text ? table_of(&pool->tree) : NULL;
    if (table) {
        uint32_t hash = hash_of(text, length);
        const NameNode *n = __atomic_load_n(row_of(table, hash), __ATOMIC_ACQUIRE);
        if (is_it(n, text, length, hash)) return n->number;
    }
    return g_number_of(pool, text, length, keep);
}

enum { MOST = 256 };
static uint32_t number_of_small(Pool *pool, const char *text, uint32_t length) {
    char small[MOST];
    if (!text || !length || length >= MOST) return g_number_of_small(pool, text, length);
    for (uint32_t i = 0; i < length; i++) {
        char c = text[i];
        if (!c) return g_number_of_small(pool, text, length);
        small[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
    }
    small[length] = 0;
    return number_of(pool, small, length, 0);
}

// Where a file's name is cut: before the last "_", or else before the last "." (in a long one, before the first "_" of its last 15 letters)
static uint32_t end_of(const char *text, uint32_t length) {                  // `length`: nowhere
    uint32_t dot = length, line = length;
    if (length >= 5) for (uint32_t i = length; i-- > 0;) {
        if (text[i] == '.' && dot == length) dot = i;
        else if (text[i] == '_' && (line == length || (length > 24 && i > length - 16))) line = i;
    }
    return line < length ? line : dot;
}
// (While it reads the list of a package the game asks for the package's own name again for every file)
static struct { const char *at; int small; FileName is; char text[60]; } g_last[8];                          // by where the text is
static uint32_t g_last_taken;
static void name_file(FileName *f, const char *text, int small, int other) {
    Pool *pool = *g_pool;
    size_t length = text ? strlen(text) : 0;
    if (!length || length >= MOST || other || !pool) { g_name_file(f, text, small, other); return; }
    const uint32_t k = ((uint32_t)(uintptr_t)text >> 2 ^ (uint32_t)(uintptr_t)text >> 7) % 8;
    const bool mine = !__atomic_exchange_n(&g_last_taken, 1, __ATOMIC_ACQUIRE), known = mine && g_last[k].at == text && g_last[k].small == small && !strcmp(g_last[k].text, text);
    if (known) *f = g_last[k].is;
    if (mine) __atomic_store_n(&g_last_taken, 0, __ATOMIC_RELEASE);
    if (known) return;
    uint32_t cut = end_of(text, (uint32_t)length), rest = (uint32_t)length - cut;
    char beginning[MOST];
    memcpy(beginning, text, cut);
    beginning[cut] = 0;
    f->name = small ? number_of_small(pool, beginning, cut) : number_of(pool, beginning, cut, 0);
    f->end = !rest ? *g_no_name : small ? number_of_small(pool, text + cut, rest) : number_of(pool, text + cut, rest, 0);
    if (length >= sizeof g_last[k].text || __atomic_exchange_n(&g_last_taken, 1, __ATOMIC_ACQUIRE)) return;
    g_last[k].at = text;
    g_last[k].small = small;
    g_last[k].is = *f;
    memcpy(g_last[k].text, text, length + 1);
    __atomic_store_n(&g_last_taken, 0, __ATOMIC_RELEASE);
}

// ---- 3. the tree of all files ----------------------------------------------------------------------------------------------
typedef struct FileNode { struct FileNode *right, *left, *up; uint32_t color; FileName key; struct File *file; } FileNode;
typedef struct File { uint32_t a[3]; FileName name; uint32_t b[5]; uint16_t version, c; } File;
typedef struct { FileNode *free; uint32_t at_once; } FileNodes;              // memory for the nodes
typedef struct { uint32_t less; struct { FileNode *last, *first, *root; uint32_t color; } end; uint32_t size; FileNodes *nodes; } FileTree;
typedef struct { uint32_t a[2]; uint32_t lock[16]; FileTree tree; } Files;
typedef struct { uint32_t a[3]; File *files, *files_end; } Package;
_Static_assert(sizeof(FileNode) == 28 && sizeof(File) == 44 && offsetof(File, version) == 40 && offsetof(Files, tree) == 72 && offsetof(FileTree, nodes) == 24 &&
               offsetof(Package, files) == 12, "the game's layout");
typedef void (*AddFiles)(Files *all, Package *p);
static AddFiles g_add_files;
static void (*g_lock)(void *lock), (*g_unlock)(void *lock);
static void (*g_insert)(FileNode *n, FileNode *under, void *end, int on_the_right);

static FileNode *new_node(FileNodes *from) {
    if (!from->free) {
        uint32_t n = from->at_once ? from->at_once : 1;
        FileNode *block = malloc(n * sizeof *block);
        if (!block) return NULL;
        for (uint32_t i = 0; i < n; i++) block[i].right = i + 1 < n ? &block[i + 1] : NULL;
        from->free = block;
    }
    FileNode *n = from->free;
    from->free = n->right;
    return n;
}

// In the order of the tree: then each search goes nearly the way of the last one, through places that are in the cache
typedef struct { uint64_t key; File *file; } InOrder;
static uint64_t key_of(const FileName *n) { return (uint64_t)n->end << 32 | n->name; }       // the end counts first
static void put_in_order(InOrder *a, InOrder *room, size_t n) {              // (those with the same key stay as they were)
    if (n < 2) return;
    size_t half = n / 2;
    put_in_order(a, room, half);
    put_in_order(a + half, room, n - half);
    if (a[half - 1].key <= a[half].key) return;
    memcpy(room, a, half * sizeof *a);
    for (size_t i = 0, j = half, k = 0; i < half; k++) a[k] = j < n && a[j].key < room[i].key ? a[j++] : room[i++];
}

static void add_files(Files *all, Package *p) {
    FileTree *t = &all->tree;
    const size_t n_files = (size_t)(p->files_end - p->files);
    InOrder *list = malloc((n_files + n_files / 2 + 1) * sizeof *list);
    if (!list) { g_add_files(all, p); return; }
    for (size_t i = 0; i < n_files; i++) list[i] = (InOrder){ key_of(&p->files[i].name), &p->files[i] };
    put_in_order(list, list + n_files, n_files);
    g_lock(all->lock);
    for (size_t i = 0; i < n_files; i++) {
        File *f = list[i].file;
        const uint64_t key = list[i].key;
        FileNode *under = NULL, *found = NULL;
        bool on_the_right = false;
        for (FileNode *n = t->end.root; n; n = on_the_right ? n->right : n->left) {
            under = n;
            on_the_right = key_of(&n->key) < key;
            if (!on_the_right) found = n;        // the first that isn't before it
        }
        if (found && found->key.name == f->name.name && found->key.end == f->name.end) {
            if (!found->file || f->version > found->file->version) found->file = f;
            continue;
        }
        FileNode *n = new_node(t->nodes);
        if (!n) break;
        n->key = f->name;
        n->file = f;
        g_insert(n, under ? under : (FileNode *)(void *)&t->end, &t->end, on_the_right);
        t->size++;
    }
    g_unlock(all->lock);
    free(list);
}

// ---- where all this is in the game --------------------------------------------------------------------------------------
#define POOL 0x1a45a8cu
#define NO_NAME 0x1a566f8u
#define LOCK 0x12ec354u
#define UNLOCK 0x12ec35cu
#define INSERT 0x1368a34u
static const uint32_t g_insert_code[5] = { 0xe92d48f0u, 0xe28db010u, 0xe3a07000u, 0xe3530000u, 0xe5c0700cu };
static const struct { uint32_t at, code[4]; void *fn, *original; } g_places[] = {
    { 0x12d3548u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xe1a08001u }, (void *)find_name, &g_find_name },
    { 0x12d2d38u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd024u, 0xe3520000u }, (void *)number_of, &g_number_of },
    { 0x12d3108u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd024u, 0xe3510000u }, (void *)number_of_small, &g_number_of_small },
    { 0x12db140u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd034u, 0xe1a0a000u }, (void *)name_file, &g_name_file },
    { 0x12dc8d8u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu, 0xe2805008u }, (void *)add_files, &g_add_files },
};

void names_apply(const SoModule *m) {
    if (!m) return;
    bool ok = !memcmp((const void *)(m->base + INSERT), g_insert_code, sizeof g_insert_code);
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++) ok = ok && !memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code);
    if (!ok) { LOGW("patch", "names are looked up the slow way: the library is not the one it was written for"); return; }
    g_pool = (Pool **)(m->base + POOL);
    g_no_name = (const uint32_t *)(m->base + NO_NAME);
    g_lock = (void (*)(void *))(m->base + LOCK);
    g_unlock = (void (*)(void *))(m->base + UNLOCK);
    g_insert = (void (*)(FileNode *, FileNode *, void *, int))(m->base + INSERT);
    // Each leads to the ones before it: the innermost comes first
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++) {
        void *original = so_hook_keep(m->base + g_places[i].at, g_places[i].fn);
        if (!original) { LOGW("patch", "names: no way to keep %#x", (unsigned)g_places[i].at); return; }
        memcpy(g_places[i].original, &original, sizeof original);
    }
    LOGI("patch", "names and files are found faster");
}
