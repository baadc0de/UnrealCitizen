// VIEW-1: the RPC harness stays on loopback whatever the ini says, changes state by POST only and refuses requests a
// web page made. The server runs in this process on a free port; requests are raw HTTP over sockets, so that the verb
// and the headers are exactly what the test says.
#if WITH_DEV_AUTOMATION_TESTS && SC_WITH_RPC
#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HttpServerModule.h"
#include "IPAddress.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "SCRpcExtension.h"
#include "SCRpcPolicy.h"
#include "SCRpcSubsystem.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

namespace
{
const TCHAR* ListenersSection = TEXT("HTTPServer.Listeners");
const TCHAR* OverridesKey = TEXT("ListenerOverrides");

struct FRpcCase
{
    FString Name, Verb, Path, Body, ExtraHeader;
    int32 ExpectCode = 200;
    int32 ExpectPokes = 0; // of the test's own route, after this case
    FString ExpectInBody;
};

/** A route of an application (the game's /sim, /cargo ... are registered the same way): it counts its calls. */
class FPokeExtension final : public ISCRpcExtension
{
public:
    int32 Pokes = 0;
    void Routes(TMap<FString, FRoute>& Out) override
    {
        Out.Add(TEXT("/test/poke"), [this](const TSharedPtr<FJsonObject>&, ISCRpcHost&, const ISCRpcHost::FReply& Reply) {
            ++Pokes;
            TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetBoolField(TEXT("ok"), true);
            Reply(O);
        });
    }
};

struct FRpcServerRun
{
    TStrongObjectPtr<UGameInstance> Game;
    TStrongObjectPtr<USCRpcSubsystem> Rpc;
    TSharedPtr<FPokeExtension> Poke;
    int32 Port = 0;
    FString SavedBind;
    bool bHadBind = false;
    TArray<FString> SavedOverrides;

    void Close()
    {
        if (Rpc) Rpc->StopServer();
        SCRpcExtensions::Remove(TEXT("SCRpcServerTests"));
        // Without a value of its own the section gets the engine's default, not no key: the HTTP server keeps the last address it
        // read when the key is missing, and "any" must not outlive the test.
        GConfig->SetString(ListenersSection, TEXT("DefaultBindAddress"), bHadBind ? *SavedBind : TEXT("localhost"), GEngineIni);
        if (SavedOverrides.IsEmpty()) GConfig->RemoveKey(ListenersSection, OverridesKey, GEngineIni);
        else GConfig->SetArray(ListenersSection, OverridesKey, SavedOverrides, GEngineIni);
        FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(GEngineIni, {FString(ListenersSection)});
        Rpc.Reset();
        Game.Reset();
    }
};

FSocket* Connect(const FInternetAddr& To)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    FSocket* S = Sockets->CreateSocket(NAME_Stream, TEXT("SCRpcServerTests"), To.GetProtocolType());
    if (S && S->Connect(To)) return S;
    if (S) Sockets->DestroySocket(S);
    return nullptr;
}

int32 FreeLoopbackPort()
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
    Addr->SetLoopbackAddress();
    Addr->SetPort(0);
    FSocket* S = Sockets->CreateSocket(NAME_Stream, TEXT("SCRpcServerTests.Port"), Addr->GetProtocolType());
    int32 Port = 0;
    if (S && S->Bind(*Addr)) Port = S->GetPortNo();
    if (S) Sockets->DestroySocket(S);
    return Port;
}

/** Sends the cases one after another; the server answers from the core ticker between updates. */
class FRpcCases final : public IAutomationLatentCommand
{
public:
    FRpcCases(FAutomationTestBase* InTest, TSharedRef<FRpcServerRun> InRun, TArray<FRpcCase> InCases) : Test(InTest), Run(InRun), Cases(MoveTemp(InCases)) {}

    bool Update() override
    {
        ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
        if (Index >= Cases.Num()) { Run->Close(); return true; }
        const FRpcCase& C = Cases[Index];
        if (!Socket)
        {
            TSharedRef<FInternetAddr> Addr = Sockets->CreateInternetAddr();
            Addr->SetLoopbackAddress();
            Addr->SetPort(Run->Port);
            Socket = Connect(*Addr);
            if (!Socket)
            {
                Test->AddError(FString::Printf(TEXT("%s: could not connect to 127.0.0.1:%d"), *C.Name, Run->Port));
                Run->Close();
                return true;
            }
            FString Text = FString::Printf(TEXT("%s %s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nConnection: close\r\n"), *C.Verb, *C.Path, Run->Port);
            if (!C.ExtraHeader.IsEmpty()) Text += C.ExtraHeader + TEXT("\r\n");
            const FTCHARToUTF8 BodyUtf8(*C.Body);
            if (C.Verb == TEXT("POST")) Text += FString::Printf(TEXT("Content-Type: application/json\r\nContent-Length: %d\r\n"), BodyUtf8.Length());
            Text += TEXT("\r\n") + (C.Verb == TEXT("POST") ? C.Body : FString());
            const FTCHARToUTF8 Utf8(*Text);
            int32 Sent = 0;
            Socket->Send(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length(), Sent);
            Socket->SetNonBlocking(true);
            Started = FPlatformTime::Seconds();
            Answer.Reset();
            return false;
        }
        uint32 Waiting = 0;
        while (Socket->HasPendingData(Waiting) && Waiting > 0)
        {
            uint8 Buffer[4096];
            int32 Read = 0;
            if (!Socket->Recv(Buffer, sizeof(Buffer), Read) || Read <= 0) break;
            Answer.Append(Buffer, Read);
        }
        const FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Answer.GetData()), Answer.Num());
        const FString Text = FString::ConstructFromPtrSize(Conv.Get(), Conv.Length());
        const int32 HeadEnd = Text.Find(TEXT("\r\n\r\n"));
        bool bComplete = false;
        if (HeadEnd != INDEX_NONE)
        {
            int32 Length = 0;
            const int32 At = Text.Find(TEXT("content-length:"), ESearchCase::IgnoreCase);
            if (At != INDEX_NONE && At < HeadEnd) Length = FCString::Atoi(*Text.Mid(At + 15));
            bComplete = Text.Len() - (HeadEnd + 4) >= Length;
        }
        const bool bTimedOut = FPlatformTime::Seconds() - Started > 20;
        if (!bComplete && !bTimedOut) return false;
        Sockets->DestroySocket(Socket);
        Socket = nullptr;
        int32 Code = 0;
        if (Text.StartsWith(TEXT("HTTP/"))) Code = FCString::Atoi(*Text.Mid(Text.Find(TEXT(" ")) + 1));
        Test->TestEqual(*FString::Printf(TEXT("%s: status"), *C.Name), Code, C.ExpectCode);
        Test->TestEqual(*FString::Printf(TEXT("%s: calls of the application route"), *C.Name), Run->Poke->Pokes, C.ExpectPokes);
        if (!C.ExpectInBody.IsEmpty())
            Test->TestTrue(*FString::Printf(TEXT("%s: answer names '%s' (got: %s)"), *C.Name, *C.ExpectInBody, *Text.Mid(FMath::Max(0, HeadEnd))), Text.Contains(C.ExpectInBody));
        ++Index;
        return false;
    }

private:
    FAutomationTestBase* Test;
    TSharedRef<FRpcServerRun> Run;
    TArray<FRpcCase> Cases;
    int32 Index = 0;
    FSocket* Socket = nullptr;
    double Started = 0;
    TArray<uint8> Answer;
};
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcPolicyTest, "SCBridge.Rpc.Policy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcPolicyTest::RunTest(const FString&)
{
    using namespace SCRpcPolicy;
    const EHttpServerRequestVerbs Get = EHttpServerRequestVerbs::VERB_GET, Post = EHttpServerRequestVerbs::VERB_POST;
    TMap<FString, TArray<FString>> Plain;
    Plain.Add(TEXT("Host"), {TEXT("127.0.0.1:8770")});
    TestFalse(TEXT("POST to a route that changes state"), Check(false, Post, Plain, TEXT("127.0.0.1")).IsRefused());
    TestFalse(TEXT("GET of a route that reads"), Check(true, Get, Plain, TEXT("127.0.0.1")).IsRefused());
    TestFalse(TEXT("POST to a route that reads"), Check(true, Post, Plain, TEXT("127.0.0.1")).IsRefused());
    TestEqual(TEXT("a caller whose address is unknown"), int32(Check(true, Get, Plain, TEXT("")).Code), 403);
    TestEqual(TEXT("GET of a route that changes state"), int32(Check(false, Get, Plain, TEXT("127.0.0.1")).Code), 405);
    TestEqual(TEXT("PUT"), int32(Check(false, EHttpServerRequestVerbs::VERB_PUT, Plain, TEXT("127.0.0.1")).Code), 405);
    TestEqual(TEXT("a caller on the network"), int32(Check(true, Get, Plain, TEXT("192.168.1.20")).Code), 403);
    TMap<FString, TArray<FString>> Page = Plain;
    Page.Add(TEXT("origin"), {TEXT("https://example.com")}); // any case
    TestEqual(TEXT("a POST with an Origin header"), int32(Check(false, Post, Page, TEXT("127.0.0.1")).Code), 403);
    TestEqual(TEXT("a GET with an Origin header"), int32(Check(true, Get, Page, TEXT("127.0.0.1")).Code), 403);
    TMap<FString, TArray<FString>> Rebound;
    Rebound.Add(TEXT("Host"), {TEXT("attacker.example:8770")});
    TestEqual(TEXT("a host name that is not loopback"), int32(Check(true, Get, Rebound, TEXT("127.0.0.1")).Code), 403);
    for (const TCHAR* Host : {TEXT("localhost"), TEXT("LOCALHOST:8770"), TEXT("127.0.0.1"), TEXT("[::1]:8770"), TEXT("[::1]")})
        TestTrue(*FString::Printf(TEXT("%s is loopback"), Host), IsLoopbackHost(Host));
    for (const TCHAR* Host : {TEXT("127.0.0.1.example.com"), TEXT("example.com:127"), TEXT("10.0.0.1:8770"), TEXT("")})
        TestFalse(*FString::Printf(TEXT("'%s' is not loopback"), Host), IsLoopbackHost(Host));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSCRpcServerTest, "SCBridge.Rpc.Server", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSCRpcServerTest::RunTest(const FString&)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FRpcServerRun> Run = MakeShared<FRpcServerRun>();
    Run->Port = FreeLoopbackPort();
    if (!TestTrue(TEXT("a free port"), Run->Port > 0)) return false;

    Run->bHadBind = GConfig->GetString(ListenersSection, TEXT("DefaultBindAddress"), Run->SavedBind, GEngineIni);
    GConfig->GetArray(ListenersSection, OverridesKey, Run->SavedOverrides, GEngineIni);
    auto Configure = [&Run](const TCHAR* DefaultBind, const FString& Entry) {
        GConfig->SetString(ListenersSection, TEXT("DefaultBindAddress"), DefaultBind, GEngineIni);
        TArray<FString> Overrides = Run->SavedOverrides;
        Overrides.Insert(Entry, 0);
        GConfig->SetArray(ListenersSection, OverridesKey, Overrides, GEngineIni);
        FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(GEngineIni, {FString(ListenersSection)});
    };
    auto Answers = [&Run, Sockets](FInternetAddr& Address) {
        Address.SetPort(Run->Port);
        FSocket* S = Connect(Address);
        if (S) Sockets->DestroySocket(S);
        return S != nullptr;
    };

    // Another module's listener already runs on the port, on another address: the harness must not join it there. (An
    // address of the loopback network, so that the test opens nothing to the outside.)
    Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.2)"), Run->Port));
    TSharedRef<FInternetAddr> Other = Sockets->CreateInternetAddr();
    bool bValid = false;
    Other->SetIp(TEXT("127.0.0.2"), bValid);
    const bool bOpened = FHttpServerModule::Get().StartListener(Run->Port).IsValid();
    if (!TestTrue(TEXT("another module's listener answers on 127.0.0.2"), bValid && bOpened && Answers(*Other)))
    {
        Run->Close();
        return false;
    }

    // An ini that opens the engine's HTTP servers to the network, by its default and by an entry for this port: the harness must
    // not follow it, and must keep what else the entry says.
    Configure(TEXT("any"), FString::Printf(TEXT("(Port=%d,BindAddress=any,ConnectionsBacklogSize=7)"), Run->Port));

    Run->Poke = MakeShared<FPokeExtension>();
    SCRpcExtensions::Add(TEXT("SCRpcServerTests"), Run->Poke.ToSharedRef());
    Run->Game.Reset(NewObject<UGameInstance>(GEngine));
    Run->Rpc.Reset(NewObject<USCRpcSubsystem>(Run->Game.Get()));
    if (!TestTrue(TEXT("the server listens"), Run->Rpc->StartServer(Run->Port, false)))
    {
        Run->Close();
        return false;
    }

    TArray<FString> Pinned;
    GConfig->GetArray(ListenersSection, OverridesKey, Pinned, GEngineIni);
    TestTrue(*FString::Printf(TEXT("the pin comes first and keeps the entry's other settings (%s)"), Pinned.IsEmpty() ? TEXT("none") : *Pinned[0]),
             !Pinned.IsEmpty() && Pinned[0].StartsWith(FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.1,"), Run->Port))
                 && Pinned[0].Contains(TEXT("ConnectionsBacklogSize=7")));

    // (1) 127.0.0.1 only: neither the address the port was open on nor this machine's network addresses answer.
    TestFalse(TEXT("127.0.0.2 does not answer any more"), Answers(*Other));
    TArray<TSharedPtr<FInternetAddr>> Adapters;
    Sockets->GetLocalAdapterAddresses(Adapters);
    int32 Tried = 0;
    for (const TSharedPtr<FInternetAddr>& A : Adapters)
    {
        // IPv4 only: the listener is an IPv4 socket, so an IPv6 address refuses whatever it is bound to.
        if (!A || A->GetProtocolType() != FNetworkProtocolTypes::IPv4 || SCRpcPolicy::IsLoopbackHost(A->ToString(false)) || Tried >= 2) continue;
        ++Tried;
        TestFalse(*FString::Printf(TEXT("%s does not answer (DefaultBindAddress=any in the ini)"), *A->ToString(false)), Answers(*A));
    }
    if (Tried == 0) AddInfo(TEXT("no IPv4 adapter address besides loopback: the bind address was not probed from outside"));

    // (2)-(5), and the same for an application's route.
    TArray<FRpcCase> Cases;
    Cases.Add({TEXT("GET /health"), TEXT("GET"), TEXT("/health"), TEXT(""), TEXT(""), 200, 0, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /state"), TEXT("GET"), TEXT("/state"), TEXT(""), TEXT(""), 200, 0, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /catalog"), TEXT("GET"), TEXT("/catalog"), TEXT(""), TEXT(""), 200, 0, TEXT("\"ok\":true")});
    Cases.Add({TEXT("GET /console"), TEXT("GET"), TEXT("/console?cmd=stat%20fps"), TEXT(""), TEXT(""), 405, 0, TEXT("POST")});
    Cases.Add({TEXT("GET /quit"), TEXT("GET"), TEXT("/quit"), TEXT(""), TEXT(""), 405, 0, TEXT("POST")});
    Cases.Add({TEXT("GET of an application route"), TEXT("GET"), TEXT("/test/poke"), TEXT(""), TEXT(""), 405, 0, TEXT("POST")});
    Cases.Add({TEXT("POST with an Origin header"), TEXT("POST"), TEXT("/test/poke"), TEXT("{}"), TEXT("Origin: https://example.com"), 403, 0, TEXT("Origin")});
    Cases.Add({TEXT("GET /health with an Origin header"), TEXT("GET"), TEXT("/health"), TEXT(""), TEXT("Origin: null"), 403, 0, TEXT("Origin")});
    Cases.Add({TEXT("POST of an application route"), TEXT("POST"), TEXT("/test/poke"), TEXT("{}"), TEXT(""), 200, 1, TEXT("\"ok\":true")});
    Cases.Add({TEXT("POST without a body"), TEXT("POST"), TEXT("/test/poke"), TEXT(""), TEXT(""), 200, 2, TEXT("\"ok\":true")});
    // The handler ran (this instance has no world, which is what it answers); the GET above never reached it.
    Cases.Add({TEXT("POST /console"), TEXT("POST"), TEXT("/console"), TEXT("{\"cmd\":\"stat fps\"}"), TEXT(""), 400, 2, TEXT("a world")});
    Cases.Add({TEXT("POST /mark"), TEXT("POST"), TEXT("/mark"), TEXT("{\"note\":\"SCRpcServerTests\"}"), TEXT(""), 200, 2, TEXT("\"ok\":true")});
    Cases.Add({TEXT("POST /health"), TEXT("POST"), TEXT("/health"), TEXT("{}"), TEXT(""), 200, 2, TEXT("\"ok\":true")});
    ADD_LATENT_AUTOMATION_COMMAND(FRpcCases(this, Run, MoveTemp(Cases)));
    return true;
}
#endif
