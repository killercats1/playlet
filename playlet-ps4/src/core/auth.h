#pragma once

#include <cstdint>
#include <string>

// Signing in to a YouTube account with the same "TV code" flow YouTube's own TV apps use:
// the console shows a short code, and the person enters it on their phone or computer.
// No password is ever typed into this app. Tokens are kept in auth.json in the data folder.
namespace auth
{
struct DeviceCode
{
    std::string error;
    std::string deviceCode;
    std::string userCode;        // e.g. "ABC-DEF-GHIJ"
    std::string verificationUrl; // where to enter it
    int intervalSeconds = 5;
    int64_t expiresAt = 0; // unix seconds
};

enum class PollResult
{
    Pending,  // not entered yet
    SlowDown, // polling too fast
    Done,     // signed in
    Denied,   // the person said no
    Expired,  // the code ran out
    Error,
};

void Load();
bool SignedIn();
std::string AccountName(); // "" if unknown

DeviceCode StartSignIn(); // network call
PollResult PollSignIn(const DeviceCode& code, std::string& error); // one check, network call

// A currently valid access token, refreshed when close to expiry; "" when signed out or the
// refresh failed. May block on the network.
std::string AccessToken();

void SignOut(); // forgets the tokens on the console and asks Google to revoke them
} // namespace auth
