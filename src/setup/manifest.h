#pragma once
// The settings Android hands the game's ScorpioJNI.init: the APK manifest's <application> meta-data,
// one "key=value" line each (ScorpioJNI.start() in the game's Java builds it from
// ApplicationInfo.metaData). Read from the binary AndroidManifest.xml; values that name a string
// resource are looked up in resources.arsc.
#include <stddef.h>

// Returns malloc'd text, or NULL if the manifest can't be read.
char *manifest_init_meta(const void *axml, size_t axml_size, const void *arsc, size_t arsc_size);
