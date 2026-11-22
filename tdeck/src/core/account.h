#pragma once
#include <Arduino.h>
#include <string>

namespace account {
void init();
bool signedIn();
std::string displayName();
void setDisplayName(const std::string&);
std::string accessToken();
std::string refreshToken();
void setTokens(const std::string& access, const std::string& refresh, int expiresIn);
void clear();
// expiry (millis epoch approximated via millis(); 0 = unknown)
unsigned long tokenExpiryMs();
bool tokenExpired();
}