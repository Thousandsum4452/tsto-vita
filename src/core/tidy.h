#pragma once
// Keeps the data folder (ux0:data/tsto-vita) tidy at every start: the log is in the folder itself (log.txt), files older
// versions left behind are deleted, and <data>/what-is-what.txt says what every file and folder there is for and which
// ones may be deleted.
void tidy_data_folder(const char *data);
