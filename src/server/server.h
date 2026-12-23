#pragma once
// The game's servers, answered inside the app. Every connection the game makes to *.tsto.local
// (the addresses setup wrote into its settings) comes here; everything else stays "offline".
void server_start(void);
