// WP-N1b: what the game module registers for its ucsim sessions: the two tick hooks (SCSimTickHooks.h, dispatched to the
// world's game instance subsystem) and the /sim RPC routes (UCSimRpc.cpp).
#pragma once

namespace UCSimGame
{
void Register();
void Unregister();
void RegisterRpc();
void UnregisterRpc();
void RegisterGrantRpc();
void UnregisterGrantRpc();
} // namespace UCSimGame
