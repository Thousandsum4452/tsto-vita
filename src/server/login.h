#pragma once
// The login (EA's Nimble "Nexus" service), answered by the built-in server: see login.c.
#include "http.h"
#include <stdbool.h>

// Where the game's Nimble SDK sends its login requests (java_nimble.c gives it this address)
#define LOGIN_HOST "nimble.tsto.local"

typedef struct {
    char user_id[24];            // the account ("pid"), digits; also the player's Mayhem id (town.c)
    char persona_id[24];         // the player's persona, digits
    char name[40];               // the persona's name
} LoginAccount;

// Answers q if it is a login request; false if it is not one.
bool login_handle(const HttpRequest *q, HttpResponse *s);

// The player's account (made at the first request if there is none yet)
const LoginAccount *login_account(void);
