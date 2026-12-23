#pragma once
// The game's XML documents. They are tinyxml2's (it is built into the game); this is how they lie in memory, how to look something
// up in one, and a faster way to read them (xml.c).
#include "../loader/so_loader.h"
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t flags; char *text, *end; } XmlText;                // xml_text() says what it says
typedef struct XmlAttribute { uintptr_t *functions; XmlText name, value; struct XmlAttribute *next; void *pool; } XmlAttribute;
typedef struct XmlNode {
    uintptr_t *functions;                        // say what kind it is
    struct XmlDocument *document;
    struct XmlNode *parent;
    XmlText value;                               // an element's name; a text
    struct XmlNode *first, *last, *previous, *next;                          // its children; its neighbours
    void *pool;                                  // where its memory came from
} XmlNode;
typedef struct { XmlNode node; uint32_t closed; XmlAttribute *attributes; } XmlElement;
typedef struct { XmlNode node; uint8_t is_cdata; } XmlTextNode;

typedef struct {                                 // the memory for one kind of them
    uintptr_t *functions;
    void **blocks, *first_blocks[10];
    int room, n;                                 // of blocks
    void *free;                                  // a list of places in them
    int used, made, most, loose;
} XmlPool;
typedef struct XmlDocument {                     // a node itself
    XmlNode node;
    uint8_t has_bom, entities;
    int error, spaces;                           // spaces: 1 to make many in a row one (nobody does)
    const char *error_1, *error_2;
    char *text;                                  // what it was read from, cut up in place: all names and texts lie in here
    XmlPool elements, attributes, texts, others;
} XmlDocument;
_Static_assert(sizeof(XmlNode) == 44 && sizeof(XmlElement) == 52 && sizeof(XmlTextNode) == 48 && sizeof(XmlAttribute) == 36 && sizeof(XmlPool) == 76 &&
               offsetof(XmlDocument, text) == 64 && sizeof(XmlDocument) == 372, "the game's layout");

const char *xml_text(XmlText *t);
// The value of an attribute (when `value` is given: only if it is that one), an element's first child element, the element after it.
// A name of NULL is any.
const char *xml_attribute(XmlNode *element, const char *name, const char *value);
XmlNode *xml_child(XmlNode *n, const char *name);
XmlNode *xml_next(XmlNode *n, const char *name);

// Reads a document, as the game would. false: something is unusual in it, nothing has changed, the game should do it itself.
// The document must be empty.
bool xml_read(XmlDocument *d, const char *text, size_t n);

bool xml_apply(const SoModule *scorpio);
