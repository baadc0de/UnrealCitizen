// WP-N1b: what the game module registers for its ucsim sessions: the two tick hooks (SCSimTickHooks.h, dispatched to the
// world's game instance subsystem) and the /sim RPC routes (UCSimRpc.cpp).
#pragma once
#include "CoreMinimal.h"

class FJsonObject;

namespace UCSimGame
{
/** An entity id from an RPC body (WP-F1): a decimal string (exact for every u64), or a JSON number that is whole and at
 *  most 2^32 - 1 (beyond that a number may already have been rounded). Absent: Default. Present but anything else (null,
 *  a fraction, a negative, a larger number, a word, an overflow): false with Error, so an invalid id is refused rather
 *  than read as another entity. */
bool EntityId(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, uint64 Default, uint64& Out, FString& Error);
void Register();
void Unregister();
void RegisterRpc();
void UnregisterRpc();
void RegisterGrantRpc();
void UnregisterGrantRpc();
} // namespace UCSimGame
