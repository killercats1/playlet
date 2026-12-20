#pragma once

#include <memory>

#include "../../app/platform.h"

// Call once at start-up, before any player is created.
void Ps4PlayerInit(int userId);
std::unique_ptr<Player> CreatePs4Player();
