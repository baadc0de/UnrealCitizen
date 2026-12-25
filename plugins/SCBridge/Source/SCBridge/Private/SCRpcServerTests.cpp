// VIEW-1: the RPC harness stays on loopback whatever the ini says, changes state by POST only and refuses requests a
// web page made. The server runs in this process on a free port; requests are raw HTTP over sockets, so that the verb
// and the headers are exactly what the test says.
#if WITH_DEV_AUTOMATION_TESTS && SC_WITH_RPC
#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "IPAddress.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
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
    TStrongObjectPtr<USCRpcSubsystem> Second; // another server of this process, on a port of its own
    TSharedPtr<FPokeExtension> Poke;
    int32 Port = 0;
    FString SavedBind;
    bool bHadBind = false;
    TArray<FString> SavedOverrides;
    bool bDirty = false; // the engine ini had changes to save before this test
    FString CommandLine; // before this test put its own state log's path into it
    const FString LogDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("SCRpcServerTests"));

    void Close()
    {
        if (Rpc) Rpc->StopServer();
        if (Second) Second->StopServer();
        if (!CommandLine.IsEmpty()) FCommandLine::Set(*CommandLine);
        IFileManager::Get().DeleteDirectory(*LogDir, false, true);
        SCRpcExtensions::Remove(TEXT("SCRpcServerTests"));
        // Without a value of its own the section gets the engine's default, not no key: the HTTP server keeps the last address it
        // read when the key is missing, and "any" must not outlive the test.
        GConfig->SetString(ListenersSection, TEXT("DefaultBindAddress"), bHadBind ? *SavedBind : TEXT("localhost"), GEngineIni);
        if (SavedOverrides.IsEmpty()) GConfig->RemoveKey(ListenersSection, OverridesKey, GEngineIni);
        else GConfig->SetArray(ListenersSection, OverridesKey, SavedOverrides, GEngineIni);
        if (FConfigFile* Ini = GConfig->FindConfigFile(GEngineIni)) Ini->Dirty = bDirty;
        FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(GEngineIni, {FString(ListenersSection)});
        Rpc.Reset();
        Second.Reset();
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

bool AnswersAt(const TCHAR* Address, int32 Port)
{
    ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    TSharedRef<FInternetAddr> To = Sockets->CreateInternetAddr();
    bool bValid = false;
    To->SetIp(Address, bValid);
    To->SetPort(Port);
    FSocket* S = bValid ? Connect(*To) : nullptr;
    if (S) Sockets->DestroySocket(S);
    return S != nullptr;
}

/** A connection to a server of this process that has not been closed yet reads as "nothing here", a closed one as an end. */
struct FCaller
{
    FSocket* Socket = nullptr;
    FCaller(const TCHAR* Address, int32 Port)
    {
        TSharedRef<FInternetAddr> To = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
        bool bValid = false;
        To->SetIp(Address, bValid);
        To->SetPort(Port);
        Socket = bValid ? Connect(*To) : nullptr;
        if (Socket) FHttpServerModule::Get().Tick(0); // accepted: from here on it is the listener's connection
    }
    ~FCaller() { if (Socket) ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket); }
    UE_NONCOPYABLE(FCaller)
    bool IsConnected() const
    {
        if (!Socket) return false;
        Socket->SetNonBlocking(true);
        Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(300));
        uint8 Byte = 0;
        int32 Read = 0;
        return Socket->Recv(&Byte, 1, Read);
    }
};

/** Waits until the server has pinned its port anew after another module's change of the listeners' section. */
class FRpcPinnedAgain final : public IAutomationLatentCommand
{
public:
    FRpcPinnedAgain(FAutomationTestBase* InTest, TSharedRef<FRpcServerRun> InRun) : Test(InTest), Run(InRun) {}
    bool Update() override
    {
        if (Started == 0) Started = FPlatformTime::Seconds();
        if (AnswersAt(TEXT("127.0.0.2"), Run->Port) && FPlatformTime::Seconds() - Started < 10) return false;
        Test->TestFalse(TEXT("after another module's change the port is on 127.0.0.1 alone again"), AnswersAt(TEXT("127.0.0.2"), Run->Port));
        return true; // the cases that follow find the routes on 127.0.0.1
    }

private:
    FAutomationTestBase* Test;
    TSharedRef<FRpcServerRun> Run;
    double Started = 0;
};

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

    // The listener's pin: an entry in front of every other, with what else the entry in force for the port says.
    const FString Address = TEXT("127.0.0.1");
    const TArray<FString> Foreign{TEXT("(Port=1,BindAddress=any)"), TEXT(" (Port=8770,BindAddress=any,ConnectionsBacklogSize=7) "), TEXT("(Port=8770,BufferSize=9)")};
    TestFalse(TEXT("an entry with another address is no pin"), IsPinned(Foreign, 8770, Address));
    const TArray<FString> With = Pin(Foreign, 8770, Address);
    TestTrue(TEXT("pinned"), IsPinned(With, 8770, Address));
    TestTrue(*FString::Printf(TEXT("the pin keeps the settings of the entry it replaces (%s)"), *With[0]),
             With.Num() == 4 && With[0].StartsWith(TEXT("(Port=8770,BindAddress=127.0.0.1,")) && With[0].Contains(TEXT("ConnectionsBacklogSize=7")) && !With[0].Contains(TEXT("BufferSize=9")));
    TestTrue(TEXT("what is pinned stays as it is"), Pin(With, 8770, Address) == With);
    TestTrue(TEXT("a port without an entry"), Pin({}, 8770, Address) == TArray<FString>{TEXT("(Port=8770,BindAddress=127.0.0.1)")});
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
    if (const FConfigFile* Ini = GConfig->FindConfigFile(GEngineIni)) Run->bDirty = Ini->Dirty;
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

    TArray<FString> Configured;
    GConfig->GetArray(ListenersSection, OverridesKey, Configured, GEngineIni);
    FConfigFile* Ini = GConfig->FindConfigFile(GEngineIni);
    if (!TestNotNull(TEXT("the engine ini"), Ini)) { Run->Close(); return false; }
    Ini->Dirty = false; // Close puts it back

    Run->Poke = MakeShared<FPokeExtension>();
    SCRpcExtensions::Add(TEXT("SCRpcServerTests"), Run->Poke.ToSharedRef());
    Run->Game.Reset(NewObject<UGameInstance>(GEngine));
    Run->Rpc.Reset(NewObject<USCRpcSubsystem>(Run->Game.Get()));
    // With its state log, in a folder of the test's own, where an earlier run has left one.
    const FString StateLog = Run->LogDir / TEXT("SCState.ndjson"), Earlier = Run->LogDir / TEXT("SCState.1.ndjson");
    IFileManager::Get().DeleteDirectory(*Run->LogDir, false, true);
    FFileHelper::SaveStringToFile(TEXT("earlier"), *StateLog);
    Run->CommandLine = FCommandLine::Get();
    FCommandLine::Set(*FString::Printf(TEXT("-SCStateLog=\"%s\" %s"), *StateLog, *Run->CommandLine));
    auto LogsAreThere = [&StateLog, &Earlier] { // the running server's, and behind it the earlier one's
        FString Now, Before;
        FFileHelper::LoadFileToString(Now, *StateLog, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite);
        FFileHelper::LoadFileToString(Before, *Earlier);
        return Now.Contains(TEXT("\"start\"")) && Before == TEXT("earlier");
    };
    if (!TestTrue(TEXT("the server listens"), Run->Rpc->StartServer(Run->Port, true)))
    {
        Run->Close();
        return false;
    }

    TestTrue(TEXT("its state log, and the earlier one"), LogsAreThere());

    // The pin is this process's and only while the listener starts: nothing of it can reach the ini on disk, whatever saves
    // the file later. (The text a save writes, whether or not one is due.)
    TArray<FString> After;
    GConfig->GetArray(ListenersSection, OverridesKey, After, GEngineIni);
    TestTrue(TEXT("the ini's own entries are back"), After == Configured);
    TestFalse(TEXT("the ini needs a save no more than before"), bool(Ini->Dirty));
    FString Saved;
    const bool bSaveAll = Ini->bCanSaveAllSections;
    Ini->bCanSaveAllSections = true; // else a save writes only the sections the engine lists
    Ini->WriteToString(Saved, Ini->Branch ? Ini->Branch->IniPath : FString()); // the path the engine saves it under: what differs from the inis below it
    Ini->bCanSaveAllSections = bSaveAll;
    TestTrue(TEXT("a save writes the ini's own entry"), Saved.Contains(FString::Printf(TEXT("(Port=%d,BindAddress=any"), Run->Port)));
    TestFalse(TEXT("a save does not write the pin"), Saved.Contains(FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.1"), Run->Port)));

    // Something stops and starts the listener: it comes back on the same address.
    FHttpServerModule::Get().StopListener(Run->Port);
    TestTrue(TEXT("the listener starts again"), FHttpServerModule::Get().StartListener(Run->Port).IsValid());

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

    // A second server in this process, on its own port. The engine's HTTP server keeps one list of addresses for all ports and
    // reads it anew here: the first port's pin must be in it, or that port comes back on the ini's address.
    const int32 SecondPort = FreeLoopbackPort();
    Run->Second.Reset(NewObject<USCRpcSubsystem>(Run->Game.Get()));
    if (!TestTrue(TEXT("a second server listens"), SecondPort > 0 && Run->Second->StartServer(SecondPort, false))) { Run->Close(); return false; }
    TestFalse(TEXT("127.0.0.2 does not answer on the second port"), AnswersAt(TEXT("127.0.0.2"), SecondPort));
    FHttpServerModule::Get().StopListener(Run->Port);
    TestTrue(TEXT("the first listener starts again beside a second server"), FHttpServerModule::Get().StartListener(Run->Port).IsValid());
    TestFalse(TEXT("127.0.0.2 does not answer on the first port"), Answers(*Other));
    TestTrue(TEXT("127.0.0.1 answers on the first port"), AnswersAt(TEXT("127.0.0.1"), Run->Port));
    Run->Second->StopServer();

    // A second server on the first one's port is refused, and the first one keeps its callers and its state log.
    {
        const FCaller Caller(TEXT("127.0.0.1"), Run->Port);
        AddExpectedErrorPlain(FString::Printf(TEXT("another session of this process has its server on port %d"), Run->Port), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("no second server on the port"), Run->Second->StartServer(Run->Port, true));
        TestTrue(TEXT("the first server's caller is still connected"), Caller.IsConnected());
        TestTrue(TEXT("the first server's state log is as it was"), LogsAreThere());
        Run->Second->StopServer();
        // One without a port has only the log to write, and that is taken.
        Run->Second->StartServer(0, true);
        TestTrue(TEXT("the state log stays with the server that has it"), LogsAreThere());
        Run->Second->StopServer();
        TestTrue(TEXT("and after the other has stopped"), LogsAreThere());
    }

    // Another module answers one of the harness's paths on its port: there is no server then, nothing of it stays on that port, and that
    // module notices nothing: its listener stays on its address, with its callers.
    {
        const int32 TakenPort = FreeLoopbackPort();
        Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.2)"), TakenPort));
        const TSharedPtr<IHttpRouter> Router = TakenPort > 0 ? FHttpServerModule::Get().StartListener(TakenPort) : nullptr;
        if (!TestTrue(TEXT("another module's listener"), Router.IsValid())) { Run->Close(); return false; }
        auto Take = [&Router](const TCHAR* Path) {
            return Router->BindRoute(FHttpPath(Path), EHttpServerRequestVerbs::VERB_GET, FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback&) { return false; }));
        };
        const FHttpRouteHandle Theirs = Take(TEXT("/console"));
        const FCaller Caller(TEXT("127.0.0.2"), TakenPort);
        AddExpectedErrorPlain(TEXT("something else in this process, which answers /console"), EAutomationExpectedErrorFlags::Contains, 1);
        TestFalse(TEXT("no server where /console is another module's"), Run->Second->StartServer(TakenPort, false));
        TestTrue(TEXT("the other module's caller is still connected"), Caller.IsConnected());
        TestTrue(TEXT("its listener is where it was"), AnswersAt(TEXT("127.0.0.2"), TakenPort) && !AnswersAt(TEXT("127.0.0.1"), TakenPort));
        for (const TCHAR* Path : {TEXT("/health"), TEXT("/quit"), TEXT("/test/poke")})
        {
            const FHttpRouteHandle Free = Take(Path);
            TestTrue(*FString::Printf(TEXT("%s was given back"), Path), Free.IsValid());
            if (Free) Router->UnbindRoute(Free);
        }
        FHttpServerModule::Get().StopListener(TakenPort);
        FHttpServerModule::Get().StartListener(TakenPort);
        TestTrue(TEXT("and where the ini has it when it starts again"), AnswersAt(TEXT("127.0.0.2"), TakenPort));
        Router->UnbindRoute(Theirs);
        TestTrue(TEXT("the server starts once the path is free"), Run->Second->StartServer(TakenPort, false));
        TestTrue(TEXT("on 127.0.0.1"), AnswersAt(TEXT("127.0.0.1"), TakenPort) && !AnswersAt(TEXT("127.0.0.2"), TakenPort));
        Run->Second->StopServer();
        FHttpServerModule::Get().StopListener(TakenPort);
    }

    // Another program has 127.0.0.1 on the port, another module of this process a listener on it at another address, whose paths are
    // free: the harness cannot have the port, and the listener goes back to where it was.
    {
        const int32 HeldPort = FreeLoopbackPort();
        Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.2)"), HeldPort));
        TSharedRef<FInternetAddr> At = Sockets->CreateInternetAddr();
        At->SetLoopbackAddress();
        At->SetPort(HeldPort);
        FSocket* Holder = Sockets->CreateSocket(NAME_Stream, TEXT("SCRpcServerTests.Holder"), At->GetProtocolType());
        const bool bHeld = Holder && Holder->Bind(*At) && Holder->Listen(1);
        if (TestTrue(TEXT("127.0.0.1 is held, 127.0.0.2 listens"), bHeld && FHttpServerModule::Get().StartListener(HeldPort).IsValid()))
        {
            AddExpectedErrorPlain(TEXT("HttpListener unable to bind"), EAutomationExpectedErrorFlags::Contains, 1);
            AddExpectedErrorPlain(FString::Printf(TEXT("no listener on 127.0.0.1:%d"), HeldPort), EAutomationExpectedErrorFlags::Contains, 1);
            TestFalse(TEXT("no server on a port that is held"), Run->Second->StartServer(HeldPort, false));
            TestTrue(TEXT("the other module's listener is back"), AnswersAt(TEXT("127.0.0.2"), HeldPort));
        }
        if (Holder) Sockets->DestroySocket(Holder);
        FHttpServerModule::Get().StopListener(HeldPort);
    }

    // Another module changes the section and announces it (a hotfix), then restarts the listener: for this frame it is on the ini's
    // address, which shows that the change took effect. The server's next tick pins it again.
    Configure(TEXT("localhost"), FString::Printf(TEXT("(Port=%d,BindAddress=127.0.0.2)"), Run->Port));
    FHttpServerModule::Get().StopListener(Run->Port);
    FHttpServerModule::Get().StartListener(Run->Port);
    TestTrue(TEXT("the change took effect"), Answers(*Other));
    ADD_LATENT_AUTOMATION_COMMAND(FRpcPinnedAgain(this, Run));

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
