#pragma once
// The lists of the store and the inventory (shop.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void shop_apply(const SoModule *scorpio);
void shop_forget(void);                         // another town, or another language
void shop_counting(bool on, bool first);         // the numbers of new things are being counted; first: it begins
