#pragma once
// EA's content index: which packages the game uses on the Vita.
//
// dlc/DLCIndex.zip holds one XML file that names the index of each game version:
//   <IndexFile index="dlc:DLCIndex-v4_69_UNTROUBLEDVASES_PATCH2-r497432-LYOXW1QI.zip" version="4.69.0" />
// and that one holds a <Package> per package, 5051 of them for every device and language:
//   <Package platform="all" unzip="false" minVersion="4.69.0" tier="25" ...>
//     <FileName val="4_69_ABartFuture_3H4PUH108N89:ABartFutureGame-25-r496915-L40MP7R8.zip" />
//     <UncompressedFileSize val="3100" /> (KB)  <IndexFileCRC val="2026649785" />  <Language val="all" />
//   </Package>
//
// The game picks by platform, size ("tier") and language. On the Vita (960x544, English) that is platform
// all/android, tier all/iphone/25/wav, language all/en: 1048 packages, 773 MB, the number its own loading
// screen shows ("16/1048 updates 25.0/773.3mb").
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char rel[136];               // "GROUP/NAME", the package's folder under app/files/dlc and, with ".zip", its
                                 // file under the card's dlc folder
    uint32_t crc;                // CRC32 of the package's "0" file (IndexFileCRC)
    uint32_t unpacked_kb;        // its size once unpacked
    bool unzip;                  // a video: its content also goes into dlc/ itself (dlc/intro.mp4)
} IndexPackage;

// The name of the game's index ("dlc/DLCIndex-v4_69_....zip") in the master index's XML; false if there is none.
bool index_pick(const char *master_xml, char *out, size_t n);

// The packages the game uses, each once. Returns how many; *list is malloc'd. xml must end with a 0 byte.
int index_packages(const char *xml, IndexPackage **list);
