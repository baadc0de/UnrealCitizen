// WP-N1b: what the game module registers for its ucsim sessions: the two tick hooks (SCSimTickHooks.h, dispatched to the
// world's game instance subsystem) and the /sim RPC routes (UCSimRpc.cpp).
#pragma once
#include "CoreMinimal.h"

class FJsonObject;

namespace UCSimGame
{
/** An entity id from an RPC body (WP-F1): a decimal string, exact for every u64. Absent: Default. Present but anything
 *  else (null, any JSON number, which the parser has already rounded, a word, an overflow): false with Error, so an
 *  invalid id is refused rather than read as another entity. */
bool EntityId(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, uint64 Default, uint64& Out, FString& Error);
/** Review r8: every integer field of a route through the one reader (UCCanon::FRpcPoseParser): absent, Default. */
bool IntegerField(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, int64 Min, int64 Max, int64 Default, int64& Out, FString& Error);
bool UnsignedField(const TSharedPtr<FJsonObject>& Body, const TCHAR* Key, uint64 Max, uint64 Default, uint64& Out, FString& Error);
/** The grant routes' resource id: a hexadecimal string ("id"), never zero. */
bool ResourceId(const TSharedPtr<FJsonObject>& Body, uint64& Out);
void Register();
void Unregister();
void RegisterRpc();
void UnregisterRpc();
void RegisterGrantRpc();
void UnregisterGrantRpc();
} // namespace UCSimGame
