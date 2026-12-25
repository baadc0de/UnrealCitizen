// Who may call the RPC harness (WP-H1) and how: the server is a local test channel that runs console commands, quits
// the app and writes files, so a request is answered only when it comes from this machine and cannot have been made by
// a web page. Routes that only read (/health, /state, /catalog) answer GET and POST; every other route changes state
// and answers POST only (an image tag or a link can make a GET, never a POST without an Origin header).
#pragma once
#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"
#include "HttpServerConstants.h"
#include "HttpServerRequest.h"
#include "Misc/Parse.h"

namespace SCRpcPolicy
{
struct FRefusal
{
    EHttpServerResponseCodes Code = EHttpServerResponseCodes::Ok;
    FString Error; // empty: the request is allowed
    bool IsRefused() const { return !Error.IsEmpty(); }
};

/** "127.0.0.1", "localhost" or "[::1]", with or without a port. */
inline bool IsLoopbackHost(const FString& Host)
{
    FString Name = Host.TrimStartAndEnd();
    if (Name.StartsWith(TEXT("[")))
    {
        int32 End = INDEX_NONE;
        if (!Name.FindChar(TEXT(']'), End)) return false;
        Name = Name.Mid(1, End - 1);
    }
    else if (int32 Colon = INDEX_NONE; Name.FindLastChar(TEXT(':'), Colon) && Name.Find(TEXT(":")) == Colon) Name.LeftInline(Colon);
    return Name == TEXT("127.0.0.1") || Name.Equals(TEXT("localhost"), ESearchCase::IgnoreCase) || Name == TEXT("::1");
}

/** The process a request is meant for, by its id. The port can have come to this one after the caller chose whom it calls. */
inline constexpr const TCHAR* ProcessHeader = TEXT("X-SC-Process");

/** Peer: the caller's address without its port ("" when the socket did not say: refused).
 *  bReadOnly: the route only reads. */
inline FRefusal Check(bool bReadOnly, EHttpServerRequestVerbs Verb, const TMap<FString, TArray<FString>>& Headers, const FString& Peer,
                      uint32 Own = FPlatformProcess::GetCurrentProcessId())
{
    if (!IsLoopbackHost(Peer))
        return {EHttpServerResponseCodes::Forbidden, FString::Printf(TEXT("only this machine may call the RPC harness (caller %s)"),
                                                                     Peer.IsEmpty() ? TEXT("unknown") : *Peer)};
    // A browser names the page that made the request (every cross-origin POST, and same-origin ones after a DNS
    // rebind); no script of ours sends it.
    if (Headers.Contains(TEXT("Origin")))
        return {EHttpServerResponseCodes::Forbidden, TEXT("requests from a web page (Origin header) are refused")};
    // A page whose name was re-pointed at 127.0.0.1 still sends its own name as the host.
    if (const TArray<FString>* Hosts = Headers.Find(TEXT("Host")))
        for (const FString& Host : *Hosts)
            if (!IsLoopbackHost(Host))
                return {EHttpServerResponseCodes::Forbidden, FString::Printf(TEXT("host '%s' is not this machine's loopback name"), *Host)};
    if (const TArray<FString>* Meant = Headers.Find(ProcessHeader))
        if (Meant->Num() != 1 || (*Meant)[0].TrimStartAndEnd() != LexToString(Own))
            return {EHttpServerResponseCodes::Conflict, FString::Printf(TEXT("this is process %u, not '%s': nothing was done"), Own, *FString::Join(*Meant, TEXT(", ")))};
    if (Verb == EHttpServerRequestVerbs::VERB_POST) return {};
    if (Verb == EHttpServerRequestVerbs::VERB_GET && bReadOnly) return {};
    return {EHttpServerResponseCodes::BadMethod, bReadOnly ? TEXT("GET or POST only") : TEXT("this route changes state: POST with a JSON body only")};
}

/** An entry of [HTTPServer.Listeners] ListenerOverrides as the engine reads it. */
inline FString Unwrapped(const FString& Entry) { return Entry.TrimStartAndEnd().Replace(TEXT("("), TEXT("")).Replace(TEXT(")"), TEXT("")); }
/** The entry the engine applies to Port: the first that names it (FHttpServerConfig::GetListenerConfig). */
inline const FString* FindOverride(const TArray<FString>& Overrides, int32 Port)
{
    return Overrides.FindByPredicate([Port](const FString& Entry) {
        uint32 Named = 0;
        return FParse::Value(*Unwrapped(Entry), TEXT("Port="), Named) && Named == uint32(Port);
    });
}
inline bool IsPinned(const TArray<FString>& Overrides, int32 Port, const FString& Address)
{
    const FString* Own = FindOverride(Overrides, Port);
    FString Applied;
    return Own && FParse::Value(*Unwrapped(*Own), TEXT("BindAddress="), Applied) && Applied == Address;
}
/** Overrides with an entry in front that opens Port on Address. What else the entry in force for the port sets (TLS
 *  files, buffers) follows in it: a setting's first value counts, so the pin's port and address do. */
inline TArray<FString> Pin(const TArray<FString>& Overrides, int32 Port, const FString& Address)
{
    if (IsPinned(Overrides, Port, Address)) return Overrides;
    FString Rest;
    if (const FString* Own = FindOverride(Overrides, Port))
    {
        Rest = Own->TrimStartAndEnd();
        Rest.RemoveFromStart(TEXT("("));
        Rest.RemoveFromEnd(TEXT(")"));
        Rest.InsertAt(0, TEXT(","));
    }
    TArray<FString> Out = Overrides;
    Out.Insert(FString::Printf(TEXT("(Port=%d,BindAddress=%s%s)"), Port, *Address, *Rest), 0);
    return Out;
}
} // namespace SCRpcPolicy
