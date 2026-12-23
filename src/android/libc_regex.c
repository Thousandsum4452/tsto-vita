// POSIX regular expressions (regcomp/regexec/regerror/regfree) for the game, which uses them on every
// content package name ("(.*)-r[0-9]+": the name without its revision) and in a few other places.
// The Vita's C library has none, so this is our own: the pattern is parsed into a tree, compiled to a
// small program and run on the text (see "running it").
//
// Supported: extended syntax (REG_EXTENDED) and the basic syntax's common cases, literals, ".",
// bracket sets with ranges and [:classes:], "^" "$", groups, "|", "*" "+" "?" "{m}" "{m,}" "{m,n}",
// the word boundaries "[[:<:]]" (a word starts) and "[[:>:]]" (a word ends) of Android's C library
// (from BSD; a word is letters, digits and "_"), REG_ICASE, REG_NEWLINE, REG_NOSUB, and
// REG_NOTBOL/REG_NOTEOL/REG_STARTEND when matching.
// Matching is leftmost, then greedy (like Perl, not POSIX's leftmost-longest), which gives the same
// answer for the patterns the game uses.
#include "bionic.h"
#include "../core/log.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// Android's values (OpenBSD's)
enum { B_REG_EXTENDED = 1, B_REG_ICASE = 2, B_REG_NOSUB = 4, B_REG_NEWLINE = 8 };
enum { B_REG_NOTBOL = 1, B_REG_NOTEOL = 2, B_REG_STARTEND = 4 };
enum { B_REG_NOMATCH = 1, B_REG_BADPAT = 2, B_REG_ECTYPE = 4, B_REG_EESCAPE = 5, B_REG_EBRACK = 7,
       B_REG_EPAREN = 8, B_REG_EBRACE = 9, B_REG_BADBR = 10, B_REG_ERANGE = 11, B_REG_ESPACE = 12, B_REG_BADRPT = 13 };

// Android's regex_t (32-bit): magic, number of groups, end pointer, and ours
typedef struct { int re_magic; size_t re_nsub; const char *re_endp; void *re_g; } BRegex;
typedef struct { int32_t rm_so, rm_eo; } BRegmatch;
#define RE_MAGIC 0x52454758

// ---- the parse tree ------------------------------------------------------------------------------------
typedef enum { T_CHAR, T_ANY, T_SET, T_BOL, T_EOL, T_BOW, T_EOW, T_CAT, T_ALT, T_REPEAT, T_GROUP, T_EMPTY } TType;
typedef struct Tree {
    TType t;
    int c;                                       // T_CHAR
    int set;                                     // T_SET: index into the program's sets
    int min, max;                                // T_REPEAT (max -1: no limit)
    int group;                                   // T_GROUP
    struct Tree *a, *b;                          // children (T_CAT, T_ALT: a then b; T_REPEAT, T_GROUP: a)
} Tree;

typedef struct { uint8_t bits[32]; } Set;

typedef enum { OP_CHAR, OP_ANY, OP_ANYNL, OP_SET, OP_BOL, OP_EOL, OP_BOW, OP_EOW, OP_SPLIT, OP_JMP, OP_SAVE, OP_MATCH } Op;
typedef struct { Op op; int x, y; } Ins;

typedef struct {
    Ins *code;
    int ncode, capcode;
    Set *sets;
    int nsets;
    int ngroups;
    int flags;
} Prog;

typedef struct {
    const char *p;
    int flags;
    int err;
    int ngroups;
    Prog *prog;
    Tree *nodes;                                 // all nodes, freed together
    int nnodes, capnodes;
} Parser;

static Tree *node(Parser *ps, TType t) {
    if (ps->nnodes == ps->capnodes) {            // nodes are kept in chunks so pointers stay valid
        Tree *chunk = calloc(64, sizeof(Tree));
        if (!chunk) { ps->err = B_REG_ESPACE; return NULL; }
        // the first element of each chunk links to the previous chunk through .a
        chunk[0].t = T_EMPTY;
        chunk[0].a = ps->nodes;
        ps->nodes = chunk;
        ps->nnodes = 1;
        ps->capnodes = 64;
    }
    Tree *n = &ps->nodes[ps->nnodes++];
    memset(n, 0, sizeof *n);
    n->t = t;
    return n;
}

static void free_nodes(Tree *chunk) {
    while (chunk) {
        Tree *prev = chunk[0].a;
        free(chunk);
        chunk = prev;
    }
}

static int fold(int c, int flags) { return (flags & B_REG_ICASE) ? tolower(c) : c; }

static int new_set(Parser *ps) {
    Prog *pr = ps->prog;
    Set *s = realloc(pr->sets, (size_t)(pr->nsets + 1) * sizeof *s);
    if (!s) { ps->err = B_REG_ESPACE; return -1; }
    pr->sets = s;
    memset(&s[pr->nsets], 0, sizeof s[0]);
    return pr->nsets++;
}

static void set_add(Set *s, int c, int flags) {
    c &= 255;
    s->bits[c >> 3] |= (uint8_t)(1u << (c & 7));
    if (flags & B_REG_ICASE) {
        int o = isupper(c) ? tolower(c) : islower(c) ? toupper(c) : c;
        s->bits[o >> 3] |= (uint8_t)(1u << (o & 7));
    }
}

static bool class_char(const char *name, size_t n, int c) {
#define IS(k) (n == strlen(k) && !strncmp(name, k, n))
    if (IS("alpha")) return isalpha(c);
    if (IS("digit")) return isdigit(c);
    if (IS("alnum")) return isalnum(c);
    if (IS("upper")) return isupper(c);
    if (IS("lower")) return islower(c);
    if (IS("space")) return isspace(c);
    if (IS("blank")) return c == ' ' || c == '\t';
    if (IS("punct")) return ispunct(c);
    if (IS("print")) return isprint(c);
    if (IS("graph")) return isgraph(c);
    if (IS("cntrl")) return iscntrl(c);
    if (IS("xdigit")) return isxdigit(c);
#undef IS
    return false;
}

static Tree *parse_set(Parser *ps) {             // after '['
    int idx = new_set(ps);
    if (idx < 0) return NULL;
    Set *s = &ps->prog->sets[idx];
    bool neg = false;
    if (*ps->p == '^') { neg = true; ps->p++; }
    bool first = true;
    while (*ps->p && (first || *ps->p != ']')) {
        first = false;
        if (ps->p[0] == '[' && ps->p[1] == ':') {
            const char *end = strstr(ps->p + 2, ":]");
            if (!end) { ps->err = B_REG_EBRACK; return NULL; }
            bool known = false;
            for (int c = 1; c < 256; c++) if (class_char(ps->p + 2, (size_t)(end - ps->p - 2), c)) { set_add(s, c, ps->flags); known = true; }
            if (!known) { ps->err = B_REG_ECTYPE; return NULL; }
            ps->p = end + 2;
            continue;
        }
        int lo = (unsigned char)*ps->p++;
        if (ps->p[0] == '-' && ps->p[1] && ps->p[1] != ']') {
            int hi = (unsigned char)ps->p[1];
            ps->p += 2;
            if (hi < lo) { ps->err = B_REG_ERANGE; return NULL; }
            for (int c = lo; c <= hi; c++) set_add(s, c, ps->flags);
        } else {
            set_add(s, lo, ps->flags);
        }
    }
    if (*ps->p != ']') { ps->err = B_REG_EBRACK; return NULL; }
    ps->p++;
    s = &ps->prog->sets[idx];
    if (neg) {
        for (int i = 0; i < 32; i++) s->bits[i] = (uint8_t)~s->bits[i];
        if (ps->flags & B_REG_NEWLINE) s->bits['\n' >> 3] &= (uint8_t)~(1u << ('\n' & 7));
        s->bits[0] &= 0xfe;                        // never the terminating zero
    }
    Tree *n = node(ps, T_SET);
    if (n) n->set = idx;
    return n;
}

static Tree *parse_alt(Parser *ps);

static Tree *parse_atom(Parser *ps) {
    bool ext = ps->flags & B_REG_EXTENDED;
    char c = *ps->p;
    if (ext && c == '(') {
        ps->p++;
        int g = ++ps->ngroups;
        Tree *inner = *ps->p == ')' ? node(ps, T_EMPTY) : parse_alt(ps);
        if (ps->err) return NULL;
        if (*ps->p != ')') { ps->err = B_REG_EPAREN; return NULL; }
        ps->p++;
        Tree *n = node(ps, T_GROUP);
        if (n) { n->a = inner; n->group = g; }
        return n;
    }
    if (!ext && c == '\\' && ps->p[1] == '(') {
        ps->p += 2;
        int g = ++ps->ngroups;
        Tree *inner = parse_alt(ps);
        if (ps->err) return NULL;
        if (!(ps->p[0] == '\\' && ps->p[1] == ')')) { ps->err = B_REG_EPAREN; return NULL; }
        ps->p += 2;
        Tree *n = node(ps, T_GROUP);
        if (n) { n->a = inner; n->group = g; }
        return n;
    }
    // BSD's word boundaries are written as these two whole bracket expressions (Henry Spencer's regex,
    // which Android's C library uses, treats exactly these spellings specially)
    if (c == '[' && !strncmp(ps->p, "[[:<:]]", 7)) { ps->p += 7; return node(ps, T_BOW); }
    if (c == '[' && !strncmp(ps->p, "[[:>:]]", 7)) { ps->p += 7; return node(ps, T_EOW); }
    ps->p++;
    if (c == '.') return node(ps, T_ANY);
    if (c == '[') return parse_set(ps);
    if (c == '^') return node(ps, T_BOL);
    if (c == '$') return node(ps, T_EOL);
    if (c == '\\') {
        c = *ps->p;
        if (!c) { ps->err = B_REG_EESCAPE; return NULL; }
        ps->p++;
    }
    Tree *n = node(ps, T_CHAR);
    if (n) n->c = fold((unsigned char)c, ps->flags);
    return n;
}

static bool at_repeat(Parser *ps) {
    char c = *ps->p;
    if (c == '*') return true;
    if (ps->flags & B_REG_EXTENDED) return c == '+' || c == '?' || c == '{';
    return c == '\\' && ps->p[1] == '{';
}

static Tree *parse_repeat(Parser *ps) {
    Tree *a = parse_atom(ps);
    while (a && !ps->err && at_repeat(ps)) {
        int min = 0, max = -1;
        char c = *ps->p;
        if (c == '*') ps->p++;
        else if (c == '+') { ps->p++; min = 1; }
        else if (c == '?') { ps->p++; max = 1; }
        else {                                    // {m}, {m,}, {m,n}
            ps->p += c == '\\' ? 2 : 1;
            if (!isdigit((unsigned char)*ps->p)) { ps->err = B_REG_BADBR; return NULL; }
            min = (int)strtol(ps->p, (char **)&ps->p, 10);
            max = min;
            if (*ps->p == ',') {
                ps->p++;
                max = isdigit((unsigned char)*ps->p) ? (int)strtol(ps->p, (char **)&ps->p, 10) : -1;
            }
            if (c == '\\') { if (ps->p[0] != '\\' || ps->p[1] != '}') { ps->err = B_REG_EBRACE; return NULL; } ps->p += 2; }
            else { if (*ps->p != '}') { ps->err = B_REG_EBRACE; return NULL; } ps->p++; }
            if ((max >= 0 && max < min) || min > 255 || max > 255) { ps->err = B_REG_BADBR; return NULL; }
        }
        Tree *r = node(ps, T_REPEAT);
        if (!r) return NULL;
        r->a = a;
        r->min = min;
        r->max = max;
        a = r;
    }
    return a;
}

static bool at_branch_end(Parser *ps) {
    char c = *ps->p;
    if (!c) return true;
    if (ps->flags & B_REG_EXTENDED) return c == '|' || c == ')';
    return c == '\\' && (ps->p[1] == ')' || ps->p[1] == '|');
}

static Tree *parse_cat(Parser *ps) {
    Tree *left = NULL;
    while (!ps->err && !at_branch_end(ps)) {
        if (at_repeat(ps) && !left) { ps->err = B_REG_BADRPT; return NULL; }
        Tree *t = parse_repeat(ps);
        if (!t) return NULL;
        if (!left) left = t;
        else {
            Tree *c = node(ps, T_CAT);
            if (!c) return NULL;
            c->a = left;
            c->b = t;
            left = c;
        }
    }
    return left ? left : node(ps, T_EMPTY);
}

static Tree *parse_alt(Parser *ps) {
    Tree *left = parse_cat(ps);
    while (left && !ps->err) {
        bool ext = ps->flags & B_REG_EXTENDED;
        if (ext && *ps->p == '|') ps->p++;
        else if (!ext && ps->p[0] == '\\' && ps->p[1] == '|') ps->p += 2;
        else break;
        Tree *right = parse_cat(ps);
        if (!right) return NULL;
        Tree *a = node(ps, T_ALT);
        if (!a) return NULL;
        a->a = left;
        a->b = right;
        left = a;
    }
    return left;
}

// ---- the program -----------------------------------------------------------------------------------------
static int emit(Prog *p, Op op, int x, int y) {
    if (p->ncode == p->capcode) {
        p->capcode = p->capcode ? p->capcode * 2 : 64;
        Ins *c = realloc(p->code, (size_t)p->capcode * sizeof *c);
        if (!c) return -1;
        p->code = c;
    }
    p->code[p->ncode] = (Ins){op, x, y};
    return p->ncode++;
}

static bool gen(Prog *p, const Tree *t) {
    if (p->ncode > 4000) return false;            // a pattern this big is not something the game asks for
    switch (t->t) {
    case T_EMPTY: return true;
    case T_CHAR: return emit(p, OP_CHAR, t->c, 0) >= 0;
    case T_ANY: return emit(p, (p->flags & B_REG_NEWLINE) ? OP_ANYNL : OP_ANY, 0, 0) >= 0;
    case T_SET: return emit(p, OP_SET, t->set, 0) >= 0;
    case T_BOL: return emit(p, OP_BOL, 0, 0) >= 0;
    case T_EOL: return emit(p, OP_EOL, 0, 0) >= 0;
    case T_BOW: return emit(p, OP_BOW, 0, 0) >= 0;
    case T_EOW: return emit(p, OP_EOW, 0, 0) >= 0;
    case T_CAT: return gen(p, t->a) && gen(p, t->b);
    case T_GROUP:
        return emit(p, OP_SAVE, 2 * t->group, 0) >= 0 && gen(p, t->a) && emit(p, OP_SAVE, 2 * t->group + 1, 0) >= 0;
    case T_ALT: {
        int split = emit(p, OP_SPLIT, 0, 0);
        if (split < 0) return false;
        p->code[split].x = p->ncode;
        if (!gen(p, t->a)) return false;
        int jmp = emit(p, OP_JMP, 0, 0);
        if (jmp < 0) return false;
        p->code[split].y = p->ncode;
        if (!gen(p, t->b)) return false;
        p->code[jmp].x = p->ncode;
        return true;
    }
    case T_REPEAT: {
        for (int i = 0; i < t->min; i++) if (!gen(p, t->a)) return false;
        if (t->max < 0) {                         // loop: L: SPLIT body, end; body; JMP L
            int split = emit(p, OP_SPLIT, 0, 0);
            if (split < 0) return false;
            p->code[split].x = p->ncode;
            if (!gen(p, t->a)) return false;
            if (emit(p, OP_JMP, split, 0) < 0) return false;
            p->code[split].y = p->ncode;
            return true;
        }
        int pending[256], np = 0;                 // optional copies, all leaving to the same end
        for (int i = t->min; i < t->max; i++) {
            int split = emit(p, OP_SPLIT, 0, 0);
            if (split < 0) return false;
            p->code[split].x = p->ncode;
            pending[np++] = split;
            if (!gen(p, t->a)) return false;
        }
        for (int i = 0; i < np; i++) p->code[pending[i]].y = p->ncode;
        return true;
    }
    }
    return false;
}

// ---- running it ------------------------------------------------------------------------------------------
// A Pike VM: all the ways the pattern can go are followed side by side, one text character at a time,
// in priority order (so the answer is the one a backtracking matcher would give: leftmost, then
// greedy). No recursion and no backtracking, so long texts and patterns like "(a*)*" cannot hang it
// or use up a game thread's stack.
#define MAX_GROUPS 32

typedef struct { int pc; int *caps; } Thread;
typedef struct { Thread *t; int n; } List;
typedef struct { int pc; int idx; int old; } Stack;   // idx < 0: visit pc; else put caps[idx] back to old

typedef struct {
    const Prog *p;
    const char *s;
    int begin, end, eflags;
    int ncap;                                    // ints per thread
    int *mark;                                   // per instruction: the list it was last added to
    int gen;
    Stack *stack;
    int *work;                                   // the captures being built while following jumps
} Vm;

static bool is_word(int c) { return c >= 0 && (isalnum(c) || c == '_'); }

// "^" "$" and the word boundaries, between the characters before and at pos (-1: none there).
// The word rules are BSD's: a word starts where a word character follows the line's start or a
// non-word character, and ends where a word character is followed by the line's end or a non-word one.
static bool vm_assert(const Vm *vm, Op op, int pos) {
    int c = pos < vm->end ? (unsigned char)vm->s[pos] : -1;
    int prev = pos > vm->begin ? (unsigned char)vm->s[pos - 1] : -1;
    bool nl = vm->p->flags & B_REG_NEWLINE;
    bool bol = (prev < 0 && !(vm->eflags & B_REG_NOTBOL)) || (nl && prev == '\n');
    bool eol = (c < 0 && !(vm->eflags & B_REG_NOTEOL)) || (nl && c == '\n');
    switch (op) {
    case OP_BOL: return bol;
    case OP_EOL: return eol;
    case OP_BOW: return (bol || (prev >= 0 && !is_word(prev))) && is_word(c);
    case OP_EOW: return is_word(prev) && (eol || (c >= 0 && !is_word(c)));
    default: return false;
    }
}

// Adds pc (and everything reachable from it without reading a character) to the list.
static void vm_add(Vm *vm, List *l, int pc0, const int *caps, int pos, int *pool) {
    memcpy(vm->work, caps, (size_t)vm->ncap * sizeof(int));
    int sp = 0;
    vm->stack[sp++] = (Stack){pc0, -1, 0};
    while (sp) {
        Stack e = vm->stack[--sp];
        if (e.idx >= 0) { vm->work[e.idx] = e.old; continue; }
        int pc = e.pc;
        if (vm->mark[pc] == vm->gen) continue;
        vm->mark[pc] = vm->gen;
        const Ins *in = &vm->p->code[pc];
        switch (in->op) {
        case OP_JMP: vm->stack[sp++] = (Stack){in->x, -1, 0}; break;
        case OP_SPLIT:                           // x first: pushed last
            vm->stack[sp++] = (Stack){in->y, -1, 0};
            vm->stack[sp++] = (Stack){in->x, -1, 0};
            break;
        case OP_SAVE:
            vm->stack[sp++] = (Stack){0, in->x, vm->work[in->x]};
            vm->work[in->x] = pos;
            vm->stack[sp++] = (Stack){pc + 1, -1, 0};
            break;
        case OP_BOL: case OP_EOL: case OP_BOW: case OP_EOW:
            if (vm_assert(vm, in->op, pos)) vm->stack[sp++] = (Stack){pc + 1, -1, 0};
            break;
        default: {                               // reads a character, or the match itself
            Thread *t = &l->t[l->n];
            t->pc = pc;
            t->caps = pool + (size_t)l->n * (size_t)vm->ncap;
            memcpy(t->caps, vm->work, (size_t)vm->ncap * sizeof(int));
            l->n++;
            break;
        }
        }
    }
}

static bool vm_char(const Vm *vm, const Ins *in, int c) {
    if (c < 0) return false;
    switch (in->op) {
    case OP_CHAR: return fold(c, vm->p->flags) == in->x;
    case OP_ANY: return true;
    case OP_ANYNL: return c != '\n';
    case OP_SET: return (vm->p->sets[in->x].bits[c >> 3] >> (c & 7)) & 1;
    default: return false;
    }
}

// Returns true and fills out (ncap ints) when the pattern matches somewhere in s[begin, end).
static bool vm_run(const Prog *p, const char *s, int begin, int end, int eflags, int *out) {
    int n = p->ncode, ncap = 2 * (p->ngroups + 1);
    size_t threads = (size_t)n * sizeof(Thread), caps = (size_t)n * (size_t)ncap * sizeof(int);
    char *mem = malloc(2 * threads + 2 * caps + (size_t)n * sizeof(int) + (size_t)(2 * n + 2) * sizeof(Stack) +
                       (size_t)ncap * sizeof(int) * 2);
    if (!mem) return false;
    List cl = {(Thread *)mem, 0}, nl = {(Thread *)(mem + threads), 0};
    int *cpool = (int *)(mem + 2 * threads), *npool = (int *)(mem + 2 * threads + caps);
    Vm vm = {p, s, begin, end, eflags, ncap, NULL, 0, NULL, NULL};
    vm.mark = (int *)(mem + 2 * threads + 2 * caps);
    vm.stack = (Stack *)(vm.mark + n);
    vm.work = (int *)(vm.stack + 2 * n + 2);
    int *start = vm.work + ncap;
    for (int i = 0; i < n; i++) vm.mark[i] = -1;
    for (int i = 0; i < ncap; i++) start[i] = -1;

    bool matched = false;
    start[0] = begin;
    vm_add(&vm, &cl, 0, start, begin, cpool);
    for (int pos = begin;; pos++) {
        int c = pos < end ? (unsigned char)s[pos] : -1;
        vm.gen++;
        nl.n = 0;
        for (int i = 0; i < cl.n; i++) {
            const Thread *t = &cl.t[i];
            const Ins *in = &p->code[t->pc];
            if (in->op == OP_MATCH) {            // the best way so far; the ones after it rank lower
                memcpy(out, t->caps, (size_t)ncap * sizeof(int));
                out[1] = pos;
                matched = true;
                break;
            }
            if (vm_char(&vm, in, c)) vm_add(&vm, &nl, t->pc + 1, t->caps, pos + 1, npool);
        }
        if (pos >= end) break;
        if (!matched) {                          // a new try starting at the next character, ranked last
            start[0] = pos + 1;
            vm_add(&vm, &nl, 0, start, pos + 1, npool);
        }
        // Nothing left to follow: done once there is an answer. Without one, a try that stopped at an
        // assertion ("^" after a newline, a word boundary) can still succeed further on, so go on.
        if (nl.n == 0 && matched) break;
        List tl = cl; cl = nl; nl = tl;
        int *tp = cpool; cpool = npool; npool = tp;
    }
    free(mem);
    return matched;
}

// ---- the C functions ----------------------------------------------------------------------------------------
static int bx_regcomp(BRegex *re, const char *pattern, int cflags) {
    memset(re, 0, sizeof *re);
    Prog *prog = calloc(1, sizeof *prog);
    if (!prog) return B_REG_ESPACE;
    prog->flags = cflags;
    Parser ps = { .p = pattern, .flags = cflags, .prog = prog };
    Tree *t = parse_alt(&ps);
    if (!ps.err && *ps.p) ps.err = (cflags & B_REG_EXTENDED) && *ps.p == ')' ? B_REG_EPAREN : B_REG_BADPAT;
    if (!ps.err && ps.ngroups > MAX_GROUPS) ps.err = B_REG_ESPACE;
    if (!ps.err && t) {
        prog->ngroups = ps.ngroups;
        if (!gen(prog, t) || emit(prog, OP_MATCH, 0, 0) < 0) ps.err = B_REG_ESPACE;
    }
    free_nodes(ps.nodes);
    if (ps.err || !t) {
        int e = ps.err ? ps.err : B_REG_BADPAT;
        LOGW("regex", "pattern \"%s\" not understood (error %d)", pattern, e);
        free(prog->code);
        free(prog->sets);
        free(prog);
        return e;
    }
    re->re_magic = RE_MAGIC;
    re->re_nsub = (size_t)prog->ngroups;
    re->re_g = prog;
    return 0;
}

static int bx_regexec(const BRegex *re, const char *s, size_t nmatch, BRegmatch *m, int eflags) {
    if (!re || re->re_magic != RE_MAGIC) return B_REG_BADPAT;
    const Prog *p = re->re_g;
    int begin = 0, end = (int)strlen(s);
    if ((eflags & B_REG_STARTEND) && m) { begin = m[0].rm_so; end = m[0].rm_eo; }
    int caps[2 * (MAX_GROUPS + 1)];
    if (!vm_run(p, s, begin, end, eflags, caps)) return B_REG_NOMATCH;
    if (!(p->flags & B_REG_NOSUB) && m) {
        for (size_t i = 0; i < nmatch; i++) {
            bool set = i <= (size_t)p->ngroups && caps[2 * i] >= 0 && caps[2 * i + 1] >= 0;
            m[i].rm_so = set ? caps[2 * i] : -1;
            m[i].rm_eo = set ? caps[2 * i + 1] : -1;
        }
    }
    return 0;
}

static size_t bx_regerror(int err, const BRegex *re, char *buf, size_t n) {
    (void)re;
    static const char *msg[] = {"success", "no match", "invalid pattern", "invalid collating element", "invalid character class",
        "trailing backslash", "invalid back reference", "brackets [ ] not balanced", "parentheses ( ) not balanced",
        "braces { } not balanced", "invalid repetition count", "invalid range", "out of memory", "repetition with nothing before it"};
    const char *s = err >= 0 && err < (int)(sizeof msg / sizeof msg[0]) ? msg[err] : "regex error";
    if (n) snprintf(buf, n, "%s", s);
    return strlen(s) + 1;
}

static void bx_regfree(BRegex *re) {
    if (!re || re->re_magic != RE_MAGIC) return;
    Prog *p = re->re_g;
    free(p->code);
    free(p->sets);
    free(p);
    re->re_magic = 0;
    re->re_g = NULL;
}

const SymEntry g_bionic_regex_syms[] = {
    SYM_AS("regcomp", bx_regcomp), SYM_AS("regexec", bx_regexec), SYM_AS("regerror", bx_regerror),
    SYM_AS("regfree", bx_regfree),
    SYM_END
};
